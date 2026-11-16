#ifndef NIKAIDO_BACKTEST_REPOSITORY_BACKTEST_DATA_REPOSITORY_HPP
#define NIKAIDO_BACKTEST_REPOSITORY_BACKTEST_DATA_REPOSITORY_HPP

#include "nikaido_native.h"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <ormpp/dbng.hpp>

namespace ormpp {
class mysql;
class sqlite;
} // namespace ormpp

namespace nikaido::backtest::repository {

class InvalidContractSpecification : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

class NoMarketData : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

struct DatabaseConnection {
  std::string host;
  std::string username;
  std::string password;
  std::string database;
  int port{3306};
};

struct RelatedPairMarketData {
  std::uint64_t market_pair_id{};
  std::uint64_t timeframe_type_id{};
  std::string base;
  std::string quote;
  std::vector<NkbBacktestInputCandle> candles;
};

struct FundamentalObservationData {
  std::uint64_t id{};
  std::uint64_t fundamental_id{};
  std::uint64_t market_pair_id{};
  std::string fundamental_name;
  std::string category;
  std::string code;
  std::string name;
  std::string value_json;
  std::int64_t datetime_timestamp_micros{};
  std::int64_t released_at_timestamp_micros{};
  std::int64_t visible_at_timestamp_micros{};
};

struct StrategyCashFlowData {
  std::int64_t id{};
  std::uint64_t market_pair_id{};
  std::string event_type;
  std::string status;
  std::optional<std::int64_t> announced_at_timestamp_micros;
  std::optional<std::int64_t> ex_date_timestamp_micros;
  std::optional<std::int64_t> record_date_timestamp_micros;
  std::optional<std::int64_t> payable_at_timestamp_micros;
  std::int64_t available_at_timestamp_micros{};
  std::int64_t visible_at_timestamp_micros{};
  double amount_per_unit{};
  std::string source;
};

struct NewsItemData {
  std::uint64_t id{};
  std::uint64_t market_pair_id{};
  std::string source;
  std::string title;
  std::string content;
  std::int64_t published_at_timestamp_micros{};
  std::int64_t available_at_timestamp_micros{};
  std::int64_t impact_starts_at_timestamp_micros{};
  std::int64_t impact_ends_at_timestamp_micros{};
  double relevance_score{};
  double impact_score{};
  double confidence_score{};
  std::string assessment_method;
};

struct MarketDataSnapshot {
  std::uint64_t market_pair_id{};
  std::string base;
  std::string quote;
  std::string timeframe_name;
  std::string quantity_unit;
  double contract_size{};
  double tick_size{};
  double tick_value{};
  double minimum_quantity{};
  double quantity_step{};
  double initial_margin_rate{};
  std::vector<NkbBacktestInputCandle> candles;
  std::vector<NkbBacktestCashFlow> cash_flows;
  std::vector<StrategyCashFlowData> strategy_cash_flows;
  std::vector<RelatedPairMarketData> related_pairs;
  std::vector<FundamentalObservationData> fundamental_observations;
  std::vector<NewsItemData> news_items;
};

template <typename Database> class BacktestDataRepository {
public:
  explicit BacktestDataRepository(ormpp::dbng<Database> &database);

  MarketDataSnapshot load(std::uint64_t market_pair_id,
                          std::uint64_t timeframe_type_id,
                          const std::string &from,
                          const std::string &to,
                          bool include_cash_flows) const;

private:
 ormpp::dbng<Database> &database_;
};

extern template class BacktestDataRepository<ormpp::mysql>;
extern template class BacktestDataRepository<ormpp::sqlite>;

bool connect(ormpp::dbng<ormpp::mysql> &database,
            const DatabaseConnection &connection);

} // namespace nikaido::backtest::repository

#endif
