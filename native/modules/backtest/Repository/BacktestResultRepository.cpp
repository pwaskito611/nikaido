#include "BacktestResultRepository.hpp"

#include <ormpp/mysql.hpp>

#include <array>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace nikaido::backtest::repository {
namespace {

struct PairRunLock {
  std::uint64_t id{};
  std::uint64_t run_id{};
  std::string status;
};
YLT_REFL(PairRunLock, id, run_id, status);

struct RunLock {
  std::uint64_t id{};
  std::uint32_t total_pairs{};
};
YLT_REFL(RunLock, id, total_pairs);

struct CompletionCounts {
  std::uint64_t terminal{};
  std::uint64_t failed{};
};
YLT_REFL(CompletionCounts, terminal, failed);

std::string hex_literal(std::string_view value) {
  constexpr std::string_view digits = "0123456789abcdef";
  std::string result;
  if (value.size() > (result.max_size() - 3) / 2) {
    throw std::length_error("Persisted backtest result exceeds the database query limit.");
  }
  result.reserve(value.size() * 2);
  for (const auto raw_character : value) {
    const auto character = static_cast<unsigned char>(raw_character);
    result.push_back(digits[character >> 4]);
    result.push_back(digits[character & 0x0f]);
  }
  return "CONVERT(X'" + result + "' USING utf8mb4)";
}

template <typename Database>
void throw_on_error(Database &database, std::string_view operation) {
  if (database.has_error()) {
    throw std::runtime_error("Native result persistence failed while " +
                             std::string(operation) + ": " +
                             database.get_last_error());
  }
}

} // namespace

BacktestResultRepository::BacktestResultRepository(
    ormpp::dbng<ormpp::mysql> &database)
    : database_(database) {}

void BacktestResultRepository::record_success(
    std::uint64_t pair_run_id, const std::string &serialized_result) const {
  if (pair_run_id == 0 || serialized_result.empty()) {
    throw std::invalid_argument("Persisted backtest results require a pair-run ID and payload.");
  }
  if (!database_.begin()) {
    throw_on_error(database_, "starting the result transaction");
    throw std::runtime_error("Native result persistence could not start a transaction.");
  }

  try {
    const auto pair_runs = database_.query_s<PairRunLock>(
        "SELECT id, run_id, status FROM market_type_backtest_pair_run WHERE id = ? FOR UPDATE",
        pair_run_id);
    throw_on_error(database_, "locking the pair-run row");
    if (pair_runs.empty()) {
      throw std::runtime_error("The market-type pair-run row does not exist.");
    }
    const auto &pair_run = pair_runs.front();
    if (pair_run.status == "succeeded") {
      if (!database_.commit()) {
        throw_on_error(database_, "committing an already completed pair-run");
        throw std::runtime_error("Native result persistence could not commit.");
      }
      return;
    }
    if (pair_run.status != "running") {
      throw std::runtime_error("Only a running market-type pair-run can be completed natively.");
    }

    const auto run_locks = database_.query_s<RunLock>(
        "SELECT id, total_pairs FROM market_type_backtest_run WHERE id = ? FOR UPDATE",
        pair_run.run_id);
    throw_on_error(database_, "locking the parent run row");
    if (run_locks.empty()) {
      throw std::runtime_error("The market-type backtest run row does not exist.");
    }

    const auto update_pair =
        "UPDATE market_type_backtest_pair_run SET status = 'succeeded', result = " +
        hex_literal(serialized_result) +
        ", failure_message = NULL, completed_at = CURRENT_TIMESTAMP, updated_at = CURRENT_TIMESTAMP WHERE id = " +
        std::to_string(pair_run_id) + " AND status = 'running'";
    if (!database_.execute(update_pair)) {
      throw_on_error(database_, "writing the pair-run result");
      throw std::runtime_error("Native result persistence could not update the pair-run row.");
    }
    throw_on_error(database_, "writing the pair-run result");
    if (database_.get_last_affect_rows() != 1) {
      throw std::runtime_error("The market-type pair-run changed state before its result was written.");
    }

    const auto counts = database_.query_s<CompletionCounts>(
        "SELECT COUNT(CASE WHEN status IN ('succeeded', 'failed') THEN 1 END) AS terminal, "
        "COUNT(CASE WHEN status = 'failed' THEN 1 END) AS failed "
        "FROM market_type_backtest_pair_run WHERE run_id = ?",
        pair_run.run_id);
    throw_on_error(database_, "counting completed pair-runs");
    if (counts.empty()) {
      throw std::runtime_error("Native result persistence could not read pair-run completion counts.");
    }

    if (run_locks.front().total_pairs > 0 &&
        counts.front().terminal >= run_locks.front().total_pairs) {
      const auto run_status = counts.front().failed > 0
                                  ? "completed_with_failures"
                                  : "completed";
      const auto update_run =
          "UPDATE market_type_backtest_run SET status = '" +
          std::string(run_status) +
          "', completed_at = CURRENT_TIMESTAMP, updated_at = CURRENT_TIMESTAMP WHERE id = " +
          std::to_string(pair_run.run_id) + " AND status = 'running'";
      if (!database_.execute(update_run)) {
        throw_on_error(database_, "completing the parent run");
        throw std::runtime_error("Native result persistence could not update the parent run.");
      }
      throw_on_error(database_, "completing the parent run");
    }

    if (!database_.commit()) {
      throw_on_error(database_, "committing the result transaction");
      throw std::runtime_error("Native result persistence could not commit.");
    }
  } catch (...) {
    database_.rollback();
    throw;
  }
}

} // namespace nikaido::backtest::repository