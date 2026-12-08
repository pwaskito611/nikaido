use std::fs::File;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CpuReservationError {
    CgroupUnavailable,
    CgroupNotIsolated,
    InsufficientCpus,
    ReservationBusy,
    LockUnavailable,
}

pub struct CpuReservation {
    _lock: File,
    worker_cpu_ids: Vec<usize>,
}

impl CpuReservation {
    pub fn worker_cpu_id(&self, worker_index: usize) -> Option<usize> {
        self.worker_cpu_ids.get(worker_index).copied()
    }

    pub fn acquire(requested_cpus: usize) -> Result<Self, CpuReservationError> {
        #[cfg(target_os = "linux")]
        {
            linux::acquire(requested_cpus)
        }

        #[cfg(not(target_os = "linux"))]
        {
            let _ = requested_cpus;
            Err(CpuReservationError::CgroupUnavailable)
        }
    }
}

#[cfg(target_os = "linux")]
mod linux {
    use std::collections::{BTreeMap, BTreeSet};
    use std::fs::{self, File, OpenOptions};
    use std::io::{self, Write};
    use std::path::{Path, PathBuf};

    use fs2::FileExt;

    use super::{CpuReservation, CpuReservationError};

    pub(super) fn acquire(requested_cpus: usize) -> Result<CpuReservation, CpuReservationError> {
        if requested_cpus < 2 {
            return Err(CpuReservationError::CgroupUnavailable);
        }

        let cgroup_path = configured_cgroup_path()?;
        let partition = read_cgroup_file(&cgroup_path, "cpuset.cpus.partition")?;
        if partition.trim() != "isolated" {
            return Err(CpuReservationError::CgroupNotIsolated);
        }

        let lock_file = open_reservation_lock(&cgroup_path)?;
        FileExt::try_lock_exclusive(&lock_file).map_err(|error| {
            if error.kind() == io::ErrorKind::WouldBlock {
                CpuReservationError::ReservationBusy
            } else {
                CpuReservationError::LockUnavailable
            }
        })?;

        ensure_partition_idle(&cgroup_path)?;
        move_process_into_cgroup(&cgroup_path)?;
        ensure_partition_idle(&cgroup_path)?;

        let effective = parse_cpu_list(&read_cgroup_file(&cgroup_path, "cpuset.cpus.effective")?)?;
        let exclusive = parse_cpu_list(&read_cgroup_file(
            &cgroup_path,
            "cpuset.cpus.exclusive.effective",
        )?)?;
        let affinity = current_cpu_affinity()?;
        let worker_cpu_ids = select_worker_cpu_ids(
            &effective,
            &exclusive,
            &affinity,
            requested_cpus,
            read_thread_siblings,
        )?;

        Ok(CpuReservation {
            _lock: lock_file,
            worker_cpu_ids,
        })
    }

    fn configured_cgroup_path() -> Result<PathBuf, CpuReservationError> {
        let cgroup_path = std::env::var_os("NIKAIDO_BACKTEST_CPU_CGROUP")
            .map(PathBuf::from)
            .ok_or(CpuReservationError::CgroupUnavailable)?;
        if cgroup_path
            .components()
            .any(|component| component == std::path::Component::ParentDir)
            || !cgroup_path.is_absolute()
        {
            return Err(CpuReservationError::CgroupUnavailable);
        }
        fs::canonicalize(cgroup_path).map_err(|_| CpuReservationError::CgroupUnavailable)
    }

    fn move_process_into_cgroup(cgroup_path: &Path) -> Result<(), CpuReservationError> {
        let process_id = std::process::id().to_string();
        OpenOptions::new()
            .write(true)
            .open(cgroup_path.join("cgroup.procs"))
            .and_then(|mut file| file.write_all(process_id.as_bytes()))
            .map_err(|_| CpuReservationError::CgroupUnavailable)?;
        let current_cgroup = current_cgroup_path()?;
        if fs::canonicalize(current_cgroup).ok().as_deref() != Some(cgroup_path) {
            return Err(CpuReservationError::CgroupUnavailable);
        }
        Ok(())
    }

    fn ensure_partition_idle(cgroup_path: &Path) -> Result<(), CpuReservationError> {
        let current_process_id = std::process::id();
        let mut pending = vec![cgroup_path.to_path_buf()];
        while let Some(path) = pending.pop() {
            let members = read_cgroup_file(&path, "cgroup.procs")?;
            if has_foreign_process(&members, current_process_id)? {
                return Err(CpuReservationError::ReservationBusy);
            }
            for entry in fs::read_dir(path).map_err(|_| CpuReservationError::CgroupUnavailable)? {
                let entry = entry.map_err(|_| CpuReservationError::CgroupUnavailable)?;
                if entry
                    .file_type()
                    .map_err(|_| CpuReservationError::CgroupUnavailable)?
                    .is_dir()
                {
                    pending.push(entry.path());
                }
            }
        }
        Ok(())
    }

    fn has_foreign_process(
        members: &str,
        current_process_id: u32,
    ) -> Result<bool, CpuReservationError> {
        for member in members.lines() {
            let process_id = member
                .parse::<u32>()
                .map_err(|_| CpuReservationError::CgroupUnavailable)?;
            if process_id != current_process_id {
                return Ok(true);
            }
        }
        Ok(false)
    }

    fn current_cgroup_path() -> Result<PathBuf, CpuReservationError> {
        let cgroup_path = fs::read_to_string("/proc/self/cgroup")
            .map_err(|_| CpuReservationError::CgroupUnavailable)?
            .lines()
            .find_map(|line| line.strip_prefix("0::"))
            .map(PathBuf::from)
            .ok_or(CpuReservationError::CgroupUnavailable)?;
        let mount_info = fs::read_to_string("/proc/self/mountinfo")
            .map_err(|_| CpuReservationError::CgroupUnavailable)?;
        resolve_cgroup_mount(&cgroup_path, &mount_info)
            .ok_or(CpuReservationError::CgroupUnavailable)
    }

    fn resolve_cgroup_mount(cgroup_path: &Path, mount_info: &str) -> Option<PathBuf> {
        let mut best_match: Option<(usize, PathBuf)> = None;
        for line in mount_info.lines() {
            let Some((mount_fields, filesystem_fields)) = line.split_once(" - ") else {
                continue;
            };
            if filesystem_fields.split_whitespace().next() != Some("cgroup2") {
                continue;
            }
            let fields: Vec<_> = mount_fields.split_whitespace().collect();
            let (Some(root), Some(mount_point)) = (fields.get(3), fields.get(4)) else {
                continue;
            };
            let (Ok(root), Ok(mount_point)) =
                (decode_mount_path(root), decode_mount_path(mount_point))
            else {
                continue;
            };
            let Ok(suffix) = cgroup_path.strip_prefix(&root) else {
                continue;
            };
            let depth = root.components().count();
            if best_match
                .as_ref()
                .is_none_or(|(best_depth, _)| depth > *best_depth)
            {
                best_match = Some((depth, mount_point.join(suffix)));
            }
        }
        best_match.map(|(_, path)| path)
    }

    fn decode_mount_path(value: &str) -> Result<PathBuf, ()> {
        let source = value.as_bytes();
        let mut decoded = Vec::with_capacity(source.len());
        let mut index = 0;
        while index < source.len() {
            let byte = source.get(index).copied().ok_or(())?;
            if byte == b'\\' {
                let digits = source.get(index + 1..index + 4).ok_or(())?;
                let text = std::str::from_utf8(digits).map_err(|_| ())?;
                let byte = u8::from_str_radix(text, 8).map_err(|_| ())?;
                decoded.push(byte);
                index += 4;
            } else {
                decoded.push(byte);
                index += 1;
            }
        }
        String::from_utf8(decoded)
            .map(PathBuf::from)
            .map_err(|_| ())
    }

    fn read_cgroup_file(
        cgroup_path: &Path,
        file_name: &str,
    ) -> Result<String, CpuReservationError> {
        fs::read_to_string(cgroup_path.join(file_name))
            .map_err(|_| CpuReservationError::CgroupUnavailable)
    }

    fn current_cpu_affinity() -> Result<BTreeSet<u32>, CpuReservationError> {
        let status = fs::read_to_string("/proc/self/status")
            .map_err(|_| CpuReservationError::CgroupUnavailable)?;
        let cpu_list = status
            .lines()
            .find_map(|line| line.strip_prefix("Cpus_allowed_list:"))
            .ok_or(CpuReservationError::CgroupUnavailable)?;
        parse_cpu_list(cpu_list)
    }

    fn parse_cpu_list(value: &str) -> Result<BTreeSet<u32>, CpuReservationError> {
        let mut cpus = BTreeSet::new();
        for range in value.trim().split(',') {
            let (start, end) = match range.split_once('-') {
                Some((start, end)) => (
                    start
                        .parse::<u32>()
                        .map_err(|_| CpuReservationError::CgroupUnavailable)?,
                    end.parse::<u32>()
                        .map_err(|_| CpuReservationError::CgroupUnavailable)?,
                ),
                None => {
                    let cpu = range
                        .parse::<u32>()
                        .map_err(|_| CpuReservationError::CgroupUnavailable)?;
                    (cpu, cpu)
                }
            };
            if end < start || end - start > 4096 {
                return Err(CpuReservationError::CgroupUnavailable);
            }
            cpus.extend(start..=end);
        }
        if cpus.is_empty() {
            return Err(CpuReservationError::CgroupUnavailable);
        }
        Ok(cpus)
    }

    fn select_worker_cpu_ids(
        effective: &BTreeSet<u32>,
        exclusive: &BTreeSet<u32>,
        affinity: &BTreeSet<u32>,
        requested_cpus: usize,
        mut thread_siblings: impl FnMut(u32) -> Result<BTreeSet<u32>, CpuReservationError>,
    ) -> Result<Vec<usize>, CpuReservationError> {
        if !effective.is_subset(exclusive) {
            return Err(CpuReservationError::CgroupNotIsolated);
        }
        let usable = effective
            .intersection(affinity)
            .copied()
            .collect::<BTreeSet<_>>();
        let mut physical_cores = BTreeMap::new();
        for cpu in &usable {
            let siblings = thread_siblings(*cpu)?;
            if siblings.is_subset(&usable) {
                physical_cores.entry(siblings).or_insert(*cpu);
            }
        }
        if physical_cores.len() < requested_cpus {
            return Err(CpuReservationError::InsufficientCpus);
        }
        physical_cores
            .values()
            .take(requested_cpus)
            .map(|cpu| usize::try_from(*cpu).map_err(|_| CpuReservationError::CgroupUnavailable))
            .collect()
    }

    fn read_thread_siblings(cpu: u32) -> Result<BTreeSet<u32>, CpuReservationError> {
        let path = format!("/sys/devices/system/cpu/cpu{cpu}/topology/thread_siblings_list");
        let siblings =
            fs::read_to_string(path).map_err(|_| CpuReservationError::CgroupUnavailable)?;
        parse_cpu_list(&siblings)
    }

    fn open_reservation_lock(cgroup_path: &Path) -> Result<File, CpuReservationError> {
        let lock_directory = std::env::var_os("NIKAIDO_BACKTEST_CPU_LOCK_DIR")
            .map(PathBuf::from)
            .ok_or(CpuReservationError::LockUnavailable)?;
        let lock_directory =
            fs::canonicalize(lock_directory).map_err(|_| CpuReservationError::LockUnavailable)?;
        if !lock_directory.is_dir() {
            return Err(CpuReservationError::LockUnavailable);
        }
        let mut hash = 0xcbf2_9ce4_8422_2325_u64;
        for byte in cgroup_path.to_string_lossy().bytes() {
            hash = (hash ^ u64::from(byte)).wrapping_mul(0x0000_0100_0000_01b3);
        }
        OpenOptions::new()
            .create(true)
            .truncate(false)
            .read(true)
            .write(true)
            .open(lock_directory.join(format!("nikaido-backtest-cpu-{hash:016x}.lock")))
            .map_err(|_| CpuReservationError::LockUnavailable)
    }

    #[cfg(test)]
    mod tests {
        use super::{
            has_foreign_process, parse_cpu_list, resolve_cgroup_mount, select_worker_cpu_ids,
        };
        use std::collections::BTreeSet;
        use std::path::Path;

        #[test]
        fn parses_cpu_ranges_and_lists() {
            assert_eq!(
                parse_cpu_list("0-2,4,7-8").ok(),
                Some(BTreeSet::from([0, 1, 2, 4, 7, 8]))
            );
        }

        #[test]
        fn rejects_malformed_or_unbounded_cpu_ranges() {
            assert!(parse_cpu_list("4-2").is_err());
            assert!(parse_cpu_list("0-5000").is_err());
            assert!(parse_cpu_list("").is_err());
        }

        #[test]
        fn selects_one_allowed_cpu_from_each_reserved_physical_core() {
            let effective = BTreeSet::from([0, 1, 4, 5]);
            let exclusive = effective.clone();
            let affinity = effective.clone();
            assert_eq!(
                select_worker_cpu_ids(&effective, &exclusive, &affinity, 2, |cpu| {
                    Ok(match cpu {
                        0 | 4 => BTreeSet::from([0, 4]),
                        1 | 5 => BTreeSet::from([1, 5]),
                        _ => BTreeSet::new(),
                    })
                }),
                Ok(vec![0, 1])
            );
            assert_eq!(
                select_worker_cpu_ids(&effective, &BTreeSet::from([0, 1]), &affinity, 2, |_| {
                    Ok(BTreeSet::from([0]))
                }),
                Err(super::CpuReservationError::CgroupNotIsolated)
            );
        }

        #[test]
        fn rejects_two_logical_siblings_as_one_physical_core() {
            let effective = BTreeSet::from([0, 4]);
            assert_eq!(
                select_worker_cpu_ids(&effective, &effective, &effective, 2, |_| {
                    Ok(BTreeSet::from([0, 4]))
                }),
                Err(super::CpuReservationError::InsufficientCpus)
            );
        }

        #[test]
        fn resolves_cgroup_path_from_cgroup_v2_mountinfo() {
            let mount_info = "29 23 0:26 / /sys/fs/cgroup rw - cgroup2 cgroup rw\n";
            assert_eq!(
                resolve_cgroup_mount(Path::new("/system.slice/backtest.service"), mount_info),
                Some(Path::new("/sys/fs/cgroup/system.slice/backtest.service").to_path_buf())
            );
        }

        #[test]
        fn detects_processes_already_using_the_reserved_partition() {
            assert_eq!(has_foreign_process("41\n", 41), Ok(false));
            assert_eq!(has_foreign_process("41\n42\n", 41), Ok(true));
            assert!(has_foreign_process("invalid\n", 41).is_err());
        }
    }
}
