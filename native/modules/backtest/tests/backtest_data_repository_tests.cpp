#include "modules/backtest/Repository/BacktestDataRepository.hpp"

#include <ormpp/sqlite.hpp>

#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

void execute(ormpp::dbng<ormpp::sqlite> &database, const std::string &sql) {
  if (!database.execute(sql)) {
    throw std::runtime_error("Could not prepare the backtest repository test database.");
  }
}

void createFixture(ormpp::dbng<ormpp::sqlite> &database) {
  execute(database,
          "CREATE TABLE market_pair ("
          "id INTEGER PRIMARY KEY, base TEXT, quote TEXT, contract_size REAL, "
          "quantity_unit TEXT, tick_size REAL, tick_value REAL, "
          "minimum_quantity REAL, quantity_step REAL, initial_margin_rate REAL)");
    execute(database,
      "CREATE TABLE timeframe_type ("
      "id INTEGER PRIMARY KEY, name TEXT)");
  execute(database,
          "CREATE TABLE market_price ("
          "id INTEGER PRIMARY KEY, pair_id INTEGER, price_date TEXT, "
          "timeframe_type_id INTEGER, open REAL, close REAL, high REAL, "
          "low REAL, bid_open REAL, bid_high REAL, bid_low REAL, "
          "bid_close REAL, ask_open REAL, ask_high REAL, ask_low REAL, "
          "ask_close REAL, volume REAL, volume_type TEXT)");
  execute(database,
          "CREATE TABLE market_pair_cash_flows ("
          "id INTEGER PRIMARY KEY, market_pair_id INTEGER, event_type TEXT, "
          "amount_per_unit REAL, available_at TEXT, ex_date TEXT, status TEXT)");
  execute(database,
          "INSERT INTO market_pair VALUES (1, 'EUR', 'USD', 100000, 'lot', "
          "0.0001, 10, 0.01, 0.01, 5)");
  execute(database,
      "INSERT INTO timeframe_type VALUES (2, '1h'), (3, '4h')");
    execute(database,
          "INSERT INTO market_price VALUES "
          "(1, 1, '2024-01-01 10:00:00', 2, 1.0, 1.1, 1.2, 0.9, "
          "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded'),"
          "(2, 1, '2024-01-02 10:00:00', 2, 1.0, 1.1, 1.2, 0.9, "
          "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded'),"
          "(3, 1, '2024-01-03 10:00:00', 2, 1.0, 1.1, 1.2, 0.9, "
          "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded'),"
          "(4, 1, '2024-01-04 10:00:00', 2, 1.0, 1.1, 1.2, 0.9, "
          "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded'),"
          "(5, 1, '2024-01-05 10:00:00', 2, 1.0, 1.1, 1.2, 0.9, "
          "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded'),"
          "(6, 1, '2024-01-03 10:00:00', 3, 1.0, 1.1, 1.2, 0.9, "
          "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded')");
  execute(database,
          "INSERT INTO market_pair_cash_flows VALUES "
          "(1, 1, 'dividend_adjustment', 0.5, '2024-01-02 10:00:00', "
          "'2024-01-03 10:00:00', 'confirmed'),"
          "(2, 1, 'dividend_adjustment', 0.5, '2024-01-02 10:00:00', "
          "'2024-01-03 10:00:00', 'cancelled'),"
          "(3, 1, 'dividend_adjustment', 0.5, '2024-01-02 10:00:00', "
          "NULL, 'confirmed'),"
          "(4, 1, 'dividend_adjustment', 0.5, '2024-01-05 10:00:00', "
          "'2024-01-03 10:00:00', 'confirmed'),"
          "(5, 1, 'dividend_adjustment', 0.5, '2024-01-02 10:00:00', "
          "'2024-01-05 10:00:00', 'confirmed')");
}

} // namespace

int main() {
  ormpp::dbng<ormpp::sqlite> database;
  assert(database.connect(":memory:"));
  createFixture(database);

  const nikaido::backtest::repository::BacktestDataRepository repository(
      database);
  const auto snapshot = repository.load(1, 2, "2024-01-03 00:00:00",
                                        "2024-01-04 23:59:59", true);
  assert(snapshot.market_pair_id == 1);
  assert(snapshot.base == "EUR");
  assert(snapshot.quote == "USD");
  assert(snapshot.timeframe_name == "1h");
  assert(snapshot.quantity_unit == "lot");
  assert(snapshot.candles.size() == 4);
  assert(snapshot.candles.front().id == 1);
  assert(snapshot.candles.back().id == 4);
  assert(std::string(snapshot.candles.front().timestamp) ==
         "2024-01-01 10:00:00");
  assert(std::string(snapshot.candles.back().timestamp) ==
         "2024-01-04 10:00:00");
  assert(snapshot.candles[2].candle.volume_type == 1);
  assert(snapshot.cash_flows.size() == 1);
  assert(snapshot.cash_flows.front().id == 1);

  const auto without_cash_flows =
      repository.load(1, 2, "2024-01-03 00:00:00", "2024-01-04 23:59:59",
                      false);
  assert(without_cash_flows.cash_flows.empty());

  execute(database, "UPDATE market_pair SET tick_size = NULL WHERE id = 1");
  bool invalid_contract_rejected = false;
  try {
    repository.load(1, 2, "2024-01-03 00:00:00", "2024-01-04 23:59:59",
                    false);
  } catch (const nikaido::backtest::repository::
               InvalidContractSpecification &) {
    invalid_contract_rejected = true;
  }
  assert(invalid_contract_rejected);

  execute(database, "UPDATE market_pair SET tick_size = 0.0001 WHERE id = 1");
  bool missing_market_data_rejected = false;
  try {
    repository.load(1, 2, "2025-01-01 00:00:00", "2025-01-02 00:00:00",
                    false);
  } catch (const nikaido::backtest::repository::NoMarketData &) {
    missing_market_data_rejected = true;
  }
  assert(missing_market_data_rejected);
}
