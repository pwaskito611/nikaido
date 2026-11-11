#include "modules/evaluation/Repository/EvaluationResultRepository.hpp"
#include "modules/evaluation/Process/PerformanceMetrics.hpp"

#include <ormpp/sqlite.hpp>

#include <cassert>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

void execute(ormpp::dbng<ormpp::sqlite> &database, const std::string &sql) {
  if (!database.execute(sql)) {
    throw std::runtime_error(
        "Could not prepare the evaluation repository test database.");
  }
}

void create_fixture(ormpp::dbng<ormpp::sqlite> &database) {
  execute(database,
          "CREATE TABLE market_type_backtest_run ("
          "id INTEGER PRIMARY KEY, status TEXT NOT NULL)");
  execute(database,
          "CREATE TABLE market_type_backtest_pair_run ("
          "id INTEGER PRIMARY KEY, run_id INTEGER NOT NULL, "
          "pair_name TEXT NOT NULL, status TEXT NOT NULL, result TEXT)");
  execute(database,
          "INSERT INTO market_type_backtest_run VALUES "
      "(1, 'completed'), (2, 'running'), (3, 'completed')");
  execute(database,
          "INSERT INTO market_type_backtest_pair_run VALUES "
              "(1, 1, 'EUR/USD', 'succeeded', '{\"initial_capital\":1000,\"order_history\":[{\"close_date\":\"2026-10-12 10:01:00.000000\",\"profit_loss\":100,\"portfolio_entry_rejected\":false,\"capital_after_close\":1100,\"exit_fills\":[]},{\"close_date\":\"2026-10-12 10:02:00.000000\",\"profit_loss\":-50,\"portfolio_entry_rejected\":false,\"capital_after_close\":1050,\"exit_fills\":[]}],\"results\":[{\"candle\":{\"price_date\":\"2026-10-12 10:00:00\"}}]}'), "
          "(2, 1, 'GBP/USD', 'succeeded', '{\"initial_capital\":2000}'), "
          "(3, 1, 'AUD/USD', 'failed', NULL), "
          "(4, 2, 'NZD/USD', 'succeeded', '{\"initial_capital\":3000}')");

  const std::string large_result =
      "{\"payload\":\"" + std::string(16U * 1024U * 1024U, 'x') + "\"}";
  execute(database,
          "INSERT INTO market_type_backtest_run VALUES (4, 'completed')");
  execute(database,
          "INSERT INTO market_type_backtest_pair_run VALUES (2000, 4, "
          "'EUR/USD', 'succeeded', '" +
              large_result + "')");

  std::string large_run_insert =
      "INSERT INTO market_type_backtest_pair_run VALUES ";
  for (std::uint64_t id = 100; id < 1100; ++id) {
    if (id > 100) {
      large_run_insert += ',';
    }
    large_run_insert += "(" + std::to_string(id) +
                        ", 3, 'EUR/USD', 'succeeded', "
                        "'{\"order_history\":[]}')";
  }
  execute(database, large_run_insert);
}

} // namespace

int main() {
  ormpp::dbng<ormpp::sqlite> database;
  assert(database.connect(":memory:"));
  create_fixture(database);

  const nikaido::evaluation::repository::EvaluationResultRepository repository(
      database);
  const auto all_results = repository.load(1);
  assert(all_results.find("\"pair_name\":\"EUR/USD\"") != std::string::npos);
  assert(all_results.find("\"pair_name\":\"GBP/USD\"") != std::string::npos);
  assert(all_results.find("\"pair_runs\":[") != std::string::npos);
  assert(all_results.find("\"results\":[") != std::string::npos);

  const auto compact_overall_results = repository.load(1, 0, false);
  assert(compact_overall_results.find("\"results\"") == std::string::npos);
  assert(compact_overall_results.find("\"order_history\"") !=
         std::string::npos);

  const auto large_results = repository.load(3);
  std::size_t pair_result_count = 0;
  for (std::size_t position = 0;
       (position = large_results.find("\"pair_name\":", position)) !=
       std::string::npos;
       position += 12) {
    ++pair_result_count;
  }
  assert(pair_result_count == 1000);
  assert(large_results.find("\"id\":100,") != std::string::npos);
  assert(large_results.find("\"id\":1099,") != std::string::npos);

  const auto oversized_results = repository.load(4);
  assert(oversized_results.size() > 16U * 1024U * 1024U);

  const nikaido::evaluation::repository::EvaluationResultRepository bounded_repository(
      database, 128);
  bool oversized_overall_rejected = false;
  try {
    (void)bounded_repository.load(3, 0, false);
  } catch (const nikaido::evaluation::repository::EvaluationResultWorkloadLimitExceeded &) {
    oversized_overall_rejected = true;
  }
  assert(oversized_overall_rejected);

  const auto pair_result = repository.load(1, 2);
  assert(pair_result ==
         "{\"pair_runs\":[{\"id\":2,\"pair_name\":\"GBP/USD\","
         "\"result\":{\"initial_capital\":2000}}]}");

  const auto persisted_pair_result = repository.load(1, 1);
  assert(persisted_pair_result.find("\"results\":[") != std::string::npos);
  NkbEvaluationMetricsOutput metrics{};
  assert(nikaido::evaluation::calculate_persisted_pair_metrics(
             persisted_pair_result, metrics) == NKB_STATUS_OK);
  assert(metrics.closed_trade_count == 2);
  assert(metrics.has_profit_factor == 1);
  assert(std::abs(metrics.profit_factor - 2.0) < 1e-12);
  assert(std::abs(metrics.maximum_drawdown_percent -
                  (100.0 - 1050.0 / 1100.0 * 100.0)) < 1e-12);

  bool no_successful_result = false;
  try {
    repository.load(1, 3);
  } catch (const nikaido::evaluation::repository::NoEvaluationResults &) {
    no_successful_result = true;
  }
  assert(no_successful_result);

  bool incomplete_run_rejected = false;
  try {
    repository.load(2);
  } catch (const nikaido::evaluation::repository::NoEvaluationResults &) {
    incomplete_run_rejected = true;
  }
  assert(incomplete_run_rejected);

  bool invalid_run_id_rejected = false;
  try {
    repository.load(0);
  } catch (const std::invalid_argument &) {
    invalid_run_id_rejected = true;
  }
  assert(invalid_run_id_rejected);
}
