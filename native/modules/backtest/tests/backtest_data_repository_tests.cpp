#include "modules/backtest/Repository/BacktestDataRepository.hpp"

#include <ormpp/sqlite.hpp>

#include <algorithm>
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
        "CREATE TABLE market_pair_related_pairs ("
        "id INTEGER PRIMARY KEY, market_pair_id INTEGER, "
        "related_market_pair_id INTEGER, timeframe_type_id INTEGER)");
  execute(database,
          "CREATE TABLE market_price ("
          "id INTEGER PRIMARY KEY, pair_id INTEGER, price_date TEXT, "
          "timeframe_type_id INTEGER, open REAL, close REAL, high REAL, "
          "low REAL, bid_open REAL, bid_high REAL, bid_low REAL, "
          "bid_close REAL, ask_open REAL, ask_high REAL, ask_low REAL, "
          "ask_close REAL, volume REAL, volume_type TEXT)");
          execute(database,
            "CREATE TABLE fundamentals (id INTEGER PRIMARY KEY, name TEXT, "
            "category TEXT)");
          execute(database,
            "CREATE TABLE fundamental_related (fundamental_id INTEGER, "
            "pair_id INTEGER)");
          execute(database,
            "CREATE TABLE fundamental_contents (id INTEGER PRIMARY KEY, "
            "fundamental_id INTEGER, code TEXT, name TEXT, value TEXT, "
            "datetime TEXT, released_at TEXT)");
          execute(database,
            "CREATE TABLE news_items (id INTEGER PRIMARY KEY, source TEXT, "
            "title TEXT, content TEXT, published_at TEXT, available_at TEXT)");
          execute(database,
            "CREATE TABLE news_market_pair_impacts (id INTEGER PRIMARY KEY, "
            "news_item_id INTEGER, market_pair_id INTEGER, relevance_score REAL, "
            "impact_score REAL, impact_lag_seconds INTEGER, "
            "impact_duration_seconds INTEGER, confidence_score REAL, "
            "assessment_method TEXT)");
  execute(database,
          "CREATE TABLE market_pair_cash_flows ("
            "id INTEGER PRIMARY KEY, market_pair_id INTEGER, event_type TEXT, "
            "amount_per_unit REAL, announced_at TEXT, available_at TEXT, "
            "ex_date TEXT, record_date TEXT, payable_at TEXT, status TEXT, "
            "source TEXT)");
  execute(database,
          "INSERT INTO market_pair VALUES (1, 'EUR', 'USD', 100000, 'lot', "
          "0.0001, 10, 0.01, 0.01, 5)");
  execute(database,
      "INSERT INTO timeframe_type VALUES (2, '1h'), (3, '4h')");
    execute(database,
      "INSERT INTO market_pair VALUES (2, 'GBP', 'USD', 1, 'units', "
      "0.0001, 0.0001, 0.01, 0.01, 1)");
    execute(database,
      "INSERT INTO market_pair_related_pairs VALUES "
      "(1, 1, 2, 3), (2, 1, 1, 3)");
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
            "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded'),"
            "(7, 2, '2024-01-02 10:00:00', 3, 1.0, 1.1, 1.2, 0.9, "
            "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded'),"
            "(8, 2, '2024-01-03 10:00:00', 3, 1.0, 1.1, 1.2, 0.9, "
            "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded'),"
            "(9, 2, '2024-01-03 11:00:00', 3, 1.0, 1.1, 1.2, 0.9, "
            "0.99, 1.09, 0.89, 1.09, 1.01, 1.11, 0.91, 1.11, 10, 'traded')");
          execute(database,
            "INSERT INTO fundamentals VALUES (10, 'Macro', 'economic')");
          execute(database,
            "INSERT INTO fundamental_related VALUES (10, 1), (10, 2)");
          execute(database,
            "INSERT INTO fundamental_contents VALUES "
            "(1, 10, 'CPI', 'Inflation', '1.0', '2024-01-02 10:00:00', "
            "'2024-01-02 10:00:00'),"
            "(2, 10, 'CPI', 'Inflation', '2.0', '2024-01-03 10:00:00', "
            "'2024-01-03 10:00:00'),"
            "(3, 10, 'CPI', 'Inflation', '3.0', '2024-01-03 11:00:00', "
            "'2024-01-03 12:00:00'),"
            "(4, 10, 'CPI', 'Inflation', '4.0', '2024-01-04 10:00:00', "
            "'2024-01-02 00:00:00'),"
            "(5, 10, 'CPI', 'Inflation', '5.0', '2024-01-04 10:00:00', "
            "'2024-01-05 00:00:00')");
          execute(database,
            "INSERT INTO news_items VALUES "
            "(20, 'wire', 'Rates', 'decision', '2024-01-02 12:00:00', "
            "'2024-01-03 10:00:00'),"
            "(21, 'wire', 'Future', 'not available yet', '2024-01-04 10:00:00', "
            "'2024-01-05 10:00:00')");
          execute(database,
            "INSERT INTO news_market_pair_impacts VALUES "
            "(30, 20, 1, 0.9, -0.5, 1800, 3600, 0.8, 'manual'),"
            "(31, 21, 1, 1, 0.7, 0, 3600, 1, 'provider')");
  execute(database,
          "INSERT INTO market_pair_cash_flows VALUES "
            "(1, 1, 'dividend_adjustment', 0.5, '2024-01-02 00:00:00', "
            "'2024-01-02 10:00:00', '2024-01-03 10:00:00', NULL, NULL, "
            "'confirmed', 'provider'),"
            "(2, 1, 'dividend_adjustment', 0.5, '2024-01-02 00:00:00', "
            "'2024-01-02 10:00:00', '2024-01-03 10:00:00', NULL, NULL, "
            "'cancelled', 'provider'),"
            "(3, 1, 'dividend_adjustment', 0.5, '2024-01-02 00:00:00', "
            "'2024-01-02 10:00:00', NULL, NULL, NULL, 'confirmed', 'provider'),"
            "(4, 1, 'dividend_adjustment', 0.5, '2024-01-05 00:00:00', "
            "'2024-01-05 10:00:00', '2024-01-03 10:00:00', NULL, NULL, "
            "'confirmed', 'provider'),"
            "(5, 1, 'dividend_adjustment', 0.5, '2024-01-02 00:00:00', "
            "'2024-01-02 10:00:00', '2024-01-05 10:00:00', NULL, NULL, "
            "'confirmed', 'provider')");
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
    assert(snapshot.related_pairs.size() == 2);
    const auto related_pair = std::find_if(
        snapshot.related_pairs.begin(), snapshot.related_pairs.end(),
        [](const auto &pair) { return pair.market_pair_id == 2; });
    assert(related_pair != snapshot.related_pairs.end());
    assert(related_pair->timeframe_type_id == 3);
    assert(related_pair->candles.size() == 3);
    assert(related_pair->candles.front().id == 7);
    assert(related_pair->candles.back().id == 9);
    assert(snapshot.fundamental_observations.size() == 6);
    const auto delayed_fundamental = std::find_if(
        snapshot.fundamental_observations.begin(),
        snapshot.fundamental_observations.end(),
        [](const auto &observation) { return observation.id == 3; });
    assert(delayed_fundamental != snapshot.fundamental_observations.end());
    assert(delayed_fundamental->visible_at_timestamp_micros ==
      1704283200LL * 1'000'000);
    assert(std::none_of(snapshot.fundamental_observations.begin(),
         snapshot.fundamental_observations.end(),
         [](const auto &observation) { return observation.id == 5; }));
    assert(snapshot.news_items.size() == 1);
    assert(snapshot.news_items.front().id == 20);
    assert(snapshot.news_items.front().available_at_timestamp_micros ==
      1704276000LL * 1'000'000);
    assert(snapshot.strategy_cash_flows.size() == 2);
    assert(snapshot.strategy_cash_flows.front().visible_at_timestamp_micros <=
      snapshot.strategy_cash_flows.back().visible_at_timestamp_micros);
  assert(snapshot.cash_flows.size() == 1);
  assert(snapshot.cash_flows.front().id == 1);

  const auto without_cash_flows =
      repository.load(1, 2, "2024-01-03 00:00:00", "2024-01-04 23:59:59",
                      false);
  assert(without_cash_flows.cash_flows.empty());
  assert(without_cash_flows.strategy_cash_flows.size() == 2);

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
