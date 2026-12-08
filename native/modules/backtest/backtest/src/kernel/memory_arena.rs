//! Request-scoped arena. Cleanup is total and silent through `Drop`.

use crate::kernel::memory_config::MemoryConfig;

pub struct MemoryArena {
    buffer: Vec<u8>,
}

#[derive(Debug)]
pub struct ArenaError;

impl MemoryArena {
    pub fn new(config: MemoryConfig) -> Result<Self, ArenaError> {
        Ok(Self {
            buffer: Vec::with_capacity(config.arena_capacity),
        })
    }

    pub fn as_mut_slice(&mut self) -> &mut [u8] {
        &mut self.buffer
    }
}
