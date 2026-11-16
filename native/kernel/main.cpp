// native/kernel/main.cpp
#include "kernel/CliArguments.hpp"
#include "kernel/ConfigFileLoader.hpp"
#include "kernel/CommonHeaderValidator.hpp"
#include "kernel/ModuleRouter.hpp"
#include "kernel/ResponseEmitter.hpp"

#include "iguana/json_reader.hpp"

#include <exception>
#include <string>

int main(int argc, char **argv) {
  std::string execution_key;

  try {
    // ── Phase 1: PARSE CLI ──
    auto args = nikaido::kernel::parse_cli_arguments(argc, argv);
    if (!args) {
      return nikaido::kernel::emit_failure(
          "", "invalid_arguments",
          "Usage: nikaido-engine <backtest|evaluation> --key <key> --config <file>",
          2);
    }
    execution_key = args->execution_key;

    // ── Phase 2: LOAD CONFIG ──
    auto config_text = nikaido::kernel::load_config_file(args->config_path);
    if (!config_text) {
      return nikaido::kernel::emit_failure(
          execution_key, "config_unavailable",
          "The execution configuration could not be opened.", 2);
    }
    iguana::jvalue root;
    iguana::parse(root, *config_text);

    // ── Phase 3: VALIDATE HEADER (value-level, sesuai SR-2: header ≠ domain) ──
    if (auto status =
            nikaido::kernel::validate_common_header(root, execution_key);
        status != 0) {
      return status;
    }

    // ── Phase 4: ROUTE ──
    return nikaido::kernel::route_request(*args, root);
  } catch (const std::exception &exception) {
    return nikaido::kernel::emit_failure(
        execution_key, "invalid_configuration", exception.what(), 2);
  } catch (...) {
    return nikaido::kernel::emit_failure(
        execution_key, "internal_error",
        "An unexpected native engine failure occurred.", 1);
  }
}