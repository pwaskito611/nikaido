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
