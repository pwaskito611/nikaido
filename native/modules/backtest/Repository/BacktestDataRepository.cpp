#include "BacktestDataRepository.hpp"

#include <ormpp/mysql.hpp>
#ifdef NIKAIDO_ENABLE_SQLITE_REPOSITORY_TESTS
#include <ormpp/sqlite.hpp>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <string_view>
#include <stdexcept>

namespace nikaido::backtest::repository {
namespace {

struct MarketPairRecord {
  std::uint64_t id{};
  std::string base;
  std::string quote;
  std::optional<double> contract_size;
  std::optional<std::string> quantity_unit;
  std::optional<double> tick_size;
  std::optional<double> tick_value;
  std::optional<double> minimum_quantity;
  std::optional<double> quantity_step;
  std::optional<double> initial_margin_rate;

  static constexpr std::string_view get_alias_struct_name(MarketPairRecord *) {
    return "market_pair";
  }
};
YLT_REFL(MarketPairRecord, id, base, quote, contract_size, quantity_unit,
         tick_size, tick_value, minimum_quantity, quantity_step,
         initial_margin_rate);

struct MarketPriceRecord {
  std::uint64_t id{};
  std::uint64_t pair_id{};
  std::string price_date;
  std::uint64_t timeframe_type_id{};
  std::optional<double> open;
  std::optional<double> close;
  std::optional<double> high;
  std::optional<double> low;
  std::optional<double> bid_open;
  std::optional<double> bid_high;
  std::optional<double> bid_low;
  std::optional<double> bid_close;
  std::optional<double> ask_open;
  std::optional<double> ask_high;
  std::optional<double> ask_low;
  std::optional<double> ask_close;
  std::optional<double> volume;
  std::optional<std::string> volume_type;

  static constexpr std::string_view
  get_alias_struct_name(MarketPriceRecord *) {
    return "market_price";
  }
};
YLT_REFL(MarketPriceRecord, id, pair_id, price_date, timeframe_type_id, open,
         close, high, low, bid_open, bid_high, bid_low, bid_close, ask_open,
         ask_high, ask_low, ask_close, volume, volume_type);

struct TimeframeRecord {
  std::uint64_t id{};
  std::string name;

  static constexpr std::string_view
  get_alias_struct_name(TimeframeRecord *) {
    return "timeframe_type";
  }
};
YLT_REFL(TimeframeRecord, id, name);

struct CashFlowRecord {
  std::uint64_t id{};
  std::uint64_t market_pair_id{};
  std::string event_type;
  double amount_per_unit{};
  std::string available_at;
  std::optional<std::string> ex_date;
  std::string status;

  static constexpr std::string_view
  get_alias_struct_name(CashFlowRecord *) {
    return "market_pair_cash_flows";
  }
};
YLT_REFL(CashFlowRecord, id, market_pair_id, event_type, amount_per_unit,
         available_at, ex_date, status);

double required(const std::optional<double> &value, std::string_view field) {
  if (!value || !std::isfinite(*value) || *value <= 0.0) {
    throw InvalidContractSpecification(
        "The market pair has an invalid or missing " + std::string(field) +
        ".");
  }
  return *value;
}

template <typename Database>
void throwOnQueryError(Database &database, std::string_view operation) {
  if (database.has_error()) {
    throw std::runtime_error("Native database query failed while " +
                             std::string(operation) + ": " +
                             database.get_last_error());
  }
}

double valueOrNan(const std::optional<double> &value) {
  return value.value_or(std::numeric_limits<double>::quiet_NaN());
}

std::int64_t timestampMicros(const std::string &timestamp) {
  if (timestamp.size() < 19) {
    throw std::runtime_error("The database returned an invalid market timestamp.");
  }

  std::tm parsed{};
  std::istringstream input(timestamp.substr(0, 19));
  input >> std::get_time(&parsed, "%Y-%m-%d %H:%M:%S");
  if (input.fail()) {
    throw std::runtime_error("The database returned an invalid market timestamp.");
  }

  std::int64_t fractional_micros = 0;
  if (timestamp.size() > 19) {
    if (timestamp[19] != '.') {
      throw std::runtime_error("The database returned an invalid market timestamp.");
    }
    const auto fraction = timestamp.substr(20, 6);
    if (fraction.empty() ||
        !std::all_of(fraction.begin(), fraction.end(), [](unsigned char ch) {
          return std::isdigit(ch) != 0;
        })) {
      throw std::runtime_error("The database returned an invalid market timestamp.");
    }
    std::string padded = fraction;
    padded.append(6 - padded.size(), '0');
    fractional_micros = std::stoll(padded);
  }

#if defined(_WIN32)
  const auto seconds = _mkgmtime(&parsed);
#else
  const auto seconds = timegm(&parsed);
#endif
  if (seconds == static_cast<std::time_t>(-1)) {
    throw std::runtime_error("The database market timestamp is out of range.");
  }
  return static_cast<std::int64_t>(seconds) * 1'000'000 + fractional_micros;
}

void copyTimestamp(char (&target)[32], const std::string &timestamp) {
  if (timestamp.empty() || timestamp.size() >= sizeof(target)) {
    throw std::runtime_error("The database market timestamp exceeds the native ABI limit.");
  }
  std::memcpy(target, timestamp.c_str(), timestamp.size() + 1);
}

std::int32_t volumeType(const std::optional<std::string> &value) {
  if (!value) {
    return 0;
  }
  if (*value == "traded") {
    return 1;
  }
  if (*value == "tick") {
    return 2;
  }
  return 3;
}

NkbBacktestInputCandle toCandle(const MarketPriceRecord &record) {
  NkbBacktestInputCandle candle{};
  candle.candle.open = valueOrNan(record.open);
  candle.candle.high = valueOrNan(record.high);
  candle.candle.low = valueOrNan(record.low);
  candle.candle.close = valueOrNan(record.close);
  candle.candle.bid_open = valueOrNan(record.bid_open);
  candle.candle.bid_high = valueOrNan(record.bid_high);
  candle.candle.bid_low = valueOrNan(record.bid_low);
  candle.candle.bid_close = valueOrNan(record.bid_close);
  candle.candle.ask_open = valueOrNan(record.ask_open);
  candle.candle.ask_high = valueOrNan(record.ask_high);
  candle.candle.ask_low = valueOrNan(record.ask_low);
  candle.candle.ask_close = valueOrNan(record.ask_close);
  candle.candle.volume = valueOrNan(record.volume);
  candle.candle.volume_type = volumeType(record.volume_type);
  copyTimestamp(candle.timestamp, record.price_date);
  candle.timestamp_micros = timestampMicros(record.price_date);
  candle.id = record.id;
  return candle;
}

NkbBacktestCashFlow toCashFlow(const CashFlowRecord &record) {
  if (!record.ex_date) {
    throw std::runtime_error("Cash-flow data selected for a backtest must have an ex-date.");
  }
  NkbBacktestCashFlow cash_flow{};
  cash_flow.id = static_cast<std::int64_t>(record.id);
  cash_flow.event_type = record.event_type == "dividend_adjustment" ? 1 : 0;
  cash_flow.status = record.status == "confirmed" ? 1
                     : record.status == "paid" ? 2
                                               : 0;
  cash_flow.has_ex_date = 1;
  cash_flow.ex_date_timestamp_micros = timestampMicros(*record.ex_date);
  cash_flow.available_timestamp_micros = timestampMicros(record.available_at);
  cash_flow.amount_per_unit = record.amount_per_unit;
  return cash_flow;
}

} // namespace

template <typename Database>
BacktestDataRepository<Database>::BacktestDataRepository(
    ormpp::dbng<Database> &database)
    : database_(database) {}

template <typename Database>
MarketDataSnapshot BacktestDataRepository<Database>::load(
    std::uint64_t market_pair_id, std::uint64_t timeframe_type_id,
    const std::string &from, const std::string &to,
    bool include_cash_flows) const {
  if (market_pair_id == 0 || timeframe_type_id == 0 || from.empty() ||
      to.empty() || from > to) {
    throw std::invalid_argument("Native backtest market-data query parameters are invalid.");
  }

  const auto pair_rows =
      database_
          .select(ormpp::all)
          .template from<MarketPairRecord>()
          .where(ormpp::col(&MarketPairRecord::id) == market_pair_id)
          .limit(1)
          .collect();
  throwOnQueryError(database_, "loading market-pair contract data");
  if (pair_rows.empty()) {
    throw std::runtime_error("The requested market pair does not exist.");
  }
  const auto &pair = pair_rows.front();

  MarketDataSnapshot snapshot{};
  snapshot.market_pair_id = market_pair_id;
  snapshot.base = pair.base;
  snapshot.quote = pair.quote;
  const auto timeframe_rows =
      database_
          .select(ormpp::all)
          .template from<TimeframeRecord>()
          .where(ormpp::col(&TimeframeRecord::id) == timeframe_type_id)
          .limit(1)
          .collect();
  throwOnQueryError(database_, "loading timeframe name");
  if (timeframe_rows.empty()) {
    throw std::runtime_error("The requested timeframe does not exist.");
  }
  snapshot.timeframe_name = timeframe_rows.front().name;
  snapshot.quantity_unit = pair.quantity_unit.value_or("units");
  if (snapshot.quantity_unit != "units" &&
      snapshot.quantity_unit != "contract" &&
      snapshot.quantity_unit != "lot") {
    throw InvalidContractSpecification(
        "The market pair has an unsupported quantity unit.");
  }
  snapshot.contract_size = required(pair.contract_size, "contract size");
  snapshot.tick_size = required(pair.tick_size, "tick size");
  snapshot.tick_value = required(pair.tick_value, "tick value");
  snapshot.minimum_quantity =
      required(pair.minimum_quantity, "minimum quantity");
  snapshot.quantity_step = required(pair.quantity_step, "quantity step");
  snapshot.initial_margin_rate =
      required(pair.initial_margin_rate, "initial margin rate");

  auto warmup =
      database_
          .select(ormpp::all)
          .template from<MarketPriceRecord>()
          .where(ormpp::col(&MarketPriceRecord::pair_id) == market_pair_id &&
                 ormpp::col(&MarketPriceRecord::timeframe_type_id) ==
                     timeframe_type_id &&
                 ormpp::col(&MarketPriceRecord::price_date) < from)
          .order_by(ormpp::col(&MarketPriceRecord::price_date).desc(),
                    ormpp::col(&MarketPriceRecord::id).desc())
          .limit(200)
          .collect();
  throwOnQueryError(database_, "loading warm-up candles");
  std::reverse(warmup.begin(), warmup.end());

  auto ranged =
      database_
          .select(ormpp::all)
          .template from<MarketPriceRecord>()
          .where(ormpp::col(&MarketPriceRecord::pair_id) == market_pair_id &&
                 ormpp::col(&MarketPriceRecord::timeframe_type_id) ==
                     timeframe_type_id &&
                 ormpp::col(&MarketPriceRecord::price_date) >= from &&
                 ormpp::col(&MarketPriceRecord::price_date) <= to)
          .order_by(ormpp::col(&MarketPriceRecord::price_date).asc(),
                    ormpp::col(&MarketPriceRecord::id).asc())
          .collect();
  throwOnQueryError(database_, "loading in-range candles");

  snapshot.candles.reserve(warmup.size() + ranged.size());
  for (const auto &record : warmup) {
    snapshot.candles.push_back(toCandle(record));
  }
  for (const auto &record : ranged) {
    snapshot.candles.push_back(toCandle(record));
  }
  if (ranged.empty()) {
    throw NoMarketData(
        "No market price candles were found in the selected date range.");
  }

  if (include_cash_flows) {
    const auto records =
        database_
            .select(ormpp::all)
            .template from<CashFlowRecord>()
            .where(ormpp::col(&CashFlowRecord::market_pair_id) ==
                       market_pair_id &&
                   ormpp::col(&CashFlowRecord::event_type) ==
                       "dividend_adjustment" &&
                   ormpp::col(&CashFlowRecord::ex_date).not_null() &&
                   ormpp::col(&CashFlowRecord::ex_date) >= from &&
                   ormpp::col(&CashFlowRecord::ex_date) <= to &&
                   ormpp::col(&CashFlowRecord::available_at) <= to &&
                   ormpp::col(&CashFlowRecord::status) != "cancelled")
            .order_by(ormpp::col(&CashFlowRecord::ex_date).asc(),
                      ormpp::col(&CashFlowRecord::id).asc())
            .collect();
    throwOnQueryError(database_, "loading cash-flow events");
    snapshot.cash_flows.reserve(records.size());
    for (const auto &record : records) {
      snapshot.cash_flows.push_back(toCashFlow(record));
    }
  }

  return snapshot;
}

template class BacktestDataRepository<ormpp::mysql>;
#ifdef NIKAIDO_ENABLE_SQLITE_REPOSITORY_TESTS
template class BacktestDataRepository<ormpp::sqlite>;
#endif

bool connect(ormpp::dbng<ormpp::mysql> &database,
             const DatabaseConnection &connection) {
  if (connection.host.empty() || connection.database.empty() ||
      connection.port < 1 || connection.port > 65535) {
    throw std::invalid_argument("Native MySQL connection settings are invalid.");
  }
  if (!database.connect(connection.host, connection.username,
                        connection.password, connection.database, 5,
                        connection.port)) {
    throw std::runtime_error("Native MySQL connection failed: " +
                             database.get_last_error());
  }
  return true;
}

} // namespace nikaido::backtest::repository
