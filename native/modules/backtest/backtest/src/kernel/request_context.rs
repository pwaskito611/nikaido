//! Request-scoped context. Never shared across requests or threads.
//! Exposes narrow accessors so the Action layer does not name kernel types.

use crate::domain::envelope_version::EnvelopeVersion;
use crate::kernel::config_input_parser::ConfigEnvelope;
use crate::kernel::memory_arena::MemoryArena;
use crate::kernel::memory_config::MemoryConfig;

pub struct RequestContext<'req> {
    request: &'req ConfigEnvelope,
    arena: MemoryArena,
}

impl<'req> RequestContext<'req> {
    pub fn version(&self) -> EnvelopeVersion {
        self.request.version
    }

    pub fn execution_key(&self) -> &'req str {
        &self.request.execution_key
    }

    pub fn payload(&self) -> &'req serde_json::Value {
        &self.request.payload
    }

    pub fn arena(&mut self) -> &mut MemoryArena {
        &mut self.arena
    }
}

#[derive(Debug)]
pub enum ContextError {
    InvalidMemoryConfig,
}

impl ContextError {
    pub fn kind(&self) -> &'static str {
        "invalid_configuration"
    }

    pub fn message(&self) -> &'static str {
        match self {
            ContextError::InvalidMemoryConfig => "The execution configuration could not be opened.",
        }
    }
}

pub fn make_request_context<'req>(
    request: &'req ConfigEnvelope,
    memory_config: MemoryConfig,
) -> Result<RequestContext<'req>, ContextError> {
    let arena = MemoryArena::new(memory_config).map_err(|_| ContextError::InvalidMemoryConfig)?;
    Ok(RequestContext { request, arena })
}
