//! Process-level, immutable memory configuration.

use crate::kernel::config_input_parser::ConfigEnvelope;

#[derive(Debug, Clone, Copy)]
pub struct MemoryConfig {
    pub arena_capacity: usize,
}

pub fn resolve_memory_config(_envelope: &ConfigEnvelope) -> MemoryConfig {
    MemoryConfig {
        arena_capacity: 64 * 1024 * 1024,
    }
}
