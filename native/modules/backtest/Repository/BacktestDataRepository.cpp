#include "BacktestDataRepository.hpp"

#include <ormpp/mysql.hpp>
#ifdef NIKAIDO_ENABLE_SQLITE_REPOSITORY_TESTS
#include <ormpp/sqlite.hpp>
#endif

#include <algorithm>
#include <array>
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

// === Row structs ===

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

  // Langkah 1: Kembalikan alias tabel ORM untuk struct MarketPairRecord.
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

  // Langkah 1: Kembalikan alias tabel ORM untuk struct MarketPriceRecord.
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

  // Langkah 1: Kembalikan alias tabel ORM untuk struct TimeframeRecord.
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
  std::optional<std::string> announced_at;
  std::string available_at;
  std::optional<std::string> ex_date;
  std::optional<std::string> record_date;
  std::optional<std::string> payable_at;
  std::string status;
  std::optional<std::string> source;

  // Langkah 1: Kembalikan alias tabel ORM untuk struct CashFlowRecord.
  static constexpr std::string_view
  get_alias_struct_name(CashFlowRecord *) {
    return "market_pair_cash_flows";
  }
};
YLT_REFL(CashFlowRecord, id, market_pair_id, event_type, amount_per_unit,
         announced_at, available_at, ex_date, record_date, payable_at, status,
         source);

struct RelatedPairLink {
  std::uint64_t id{};
  std::uint64_t market_pair_id{};
  std::uint64_t related_market_pair_id{};
  std::optional<std::uint64_t> timeframe_type_id;

  // Langkah 1: Kembalikan alias tabel ORM untuk struct RelatedPairLink.
  static constexpr std::string_view
  get_alias_struct_name(RelatedPairLink *) {
    return "market_pair_related_pairs";
  }
};
YLT_REFL(RelatedPairLink, id, market_pair_id, related_market_pair_id,
         timeframe_type_id);

struct RelatedMarketPairRecord {
  std::uint64_t id{};
  std::string base;
  std::string quote;

  // Langkah 1: Kembalikan alias tabel ORM untuk struct RelatedMarketPairRecord.
  static constexpr std::string_view
  get_alias_struct_name(RelatedMarketPairRecord *) {
    return "market_pair";
  }
};
YLT_REFL(RelatedMarketPairRecord, id, base, quote);

struct FundamentalObservationRecord {
  std::uint64_t id{};
  std::uint64_t fundamental_id{};
  std::uint64_t market_pair_id{};
  std::string fundamental_name;
  std::optional<std::string> category;
  std::string code;
  std::string name;
  std::string value_json;
  std::string datetime;
  std::string released_at;
};
YLT_REFL(FundamentalObservationRecord, id, fundamental_id, market_pair_id,
         fundamental_name, category, code, name, value_json, datetime,
         released_at);

struct NewsItemRecord {
  std::uint64_t id{};
  std::uint64_t market_pair_id{};
  std::string source;
  std::string title;
  std::string content;
  std::string published_at;
  std::string available_at;
  double relevance_score{};
  double impact_score{};
  std::uint32_t impact_lag_seconds{};
  std::uint32_t impact_duration_seconds{};
  double confidence_score{};
  std::string assessment_method;
};
YLT_REFL(NewsItemRecord, id, market_pair_id, source, title, content,
         published_at, available_at, relevance_score, impact_score,
         impact_lag_seconds, impact_duration_seconds, confidence_score,
         assessment_method);

// === Small value helpers ===

double required(const std::optional<double> &value, std::string_view field) {
  // Langkah 1: Pastikan value ada, finite, dan lebih besar dari nol.
  if (!value || !std::isfinite(*value) || *value <= 0.0) {
    // Langkah 2: Lempar error kontrak jika value tidak valid/kosong.
    throw InvalidContractSpecification(
        "The market pair has an invalid or missing " + std::string(field) +
        ".");
  }
  // Langkah 3: Kembalikan nilai valid.
  return *value;
}

template <typename Database>
void throwOnQueryError(Database &database, std::string_view operation) {
  // Langkah 1: Cek apakah database memiliki error setelah query.
  if (database.has_error()) {
    // Langkah 2: Lempar runtime_error dengan konteks operasi dan pesan error.
    throw std::runtime_error("Native database query failed while " +
                             std::string(operation) + ": " +
                             database.get_last_error());
  }
}

double valueOrNan(const std::optional<double> &value) {
  // Langkah 1: Kembalikan value jika ada, atau NaN jika kosong.
  return value.value_or(std::numeric_limits<double>::quiet_NaN());
}

std::int64_t timestampMicros(const std::string &timestamp) {
  // Langkah 1: Validasi panjang minimum timestamp.
  if (timestamp.size() < 19) {
    throw std::runtime_error("The database returned an invalid market timestamp.");
  }

  // Langkah 2: Parse bagian tanggal/waktu utama "YYYY-MM-DD HH:MM:SS".
  std::tm parsed{};
  std::istringstream input(timestamp.substr(0, 19));
  input >> std::get_time(&parsed, "%Y-%m-%d %H:%M:%S");
  if (input.fail()) {
    throw std::runtime_error("The database returned an invalid market timestamp.");
  }

  // Langkah 3: Parse bagian fraksi detik/mikrodetik jika ada.
  std::int64_t fractional_micros = 0;
  if (timestamp.size() > 19) {
    if (timestamp[19] != '.') {
      throw std::runtime_error("The database returned an invalid market timestamp.");
    }
    const auto fraction = timestamp.substr(20, 6);
    if (fraction.empty() ||
        !std::all_of(fraction.begin(), fraction.end(), [](unsigned char ch) {
          // Langkah 3a: Pastikan setiap karakter fraksi adalah digit.
          return std::isdigit(ch) != 0;
        })) {
      throw std::runtime_error("The database returned an invalid market timestamp.");
    }
    // Langkah 3b: Pad fraksi menjadi 6 digit dan konversi ke mikrodetik.
    std::string padded = fraction;
    padded.append(6 - padded.size(), '0');
    fractional_micros = std::stoll(padded);
  }

  // Langkah 4: Konversi waktu UTC ke detik epoch secara portabel.
#if defined(_WIN32)
  const auto seconds = _mkgmtime(&parsed);
#else
  const auto seconds = timegm(&parsed);
#endif
  if (seconds == static_cast<std::time_t>(-1)) {
    throw std::runtime_error("The database market timestamp is out of range.");
  }
  // Langkah 5: Gabungkan detik epoch dan fraksi mikrodetik.
  return static_cast<std::int64_t>(seconds) * 1'000'000 + fractional_micros;
}

void copyTimestamp(char (&target)[32], const std::string &timestamp) {
  // Langkah 1: Validasi timestamp tidak kosong dan muat di buffer target.
  if (timestamp.empty() || timestamp.size() >= sizeof(target)) {
    throw std::runtime_error("The database market timestamp exceeds the native ABI limit.");
  }
  // Langkah 2: Salin timestamp termasuk null terminator.
  std::memcpy(target, timestamp.c_str(), timestamp.size() + 1);
}

std::int32_t volumeType(const std::optional<std::string> &value) {
  // Langkah 1: Nilai kosong dipetakan ke 0.
  if (!value) {
    return 0;
  }
  // Langkah 2: Petakan "traded" ke 1.
  if (*value == "traded") {
    return 1;
  }
  // Langkah 3: Petakan "tick" ke 2.
  if (*value == "tick") {
    return 2;
  }
  // Langkah 4: Nilai lain dipetakan ke 3.
  return 3;
}

NkbBacktestInputCandle toCandle(const MarketPriceRecord &record) {
  // Langkah 1: Inisialisasi struct candle.
  NkbBacktestInputCandle candle{};
  // Langkah 2: Salin OHLC utama, gunakan NaN bila kosong.
  candle.candle.open = valueOrNan(record.open);
  candle.candle.high = valueOrNan(record.high);
  candle.candle.low = valueOrNan(record.low);
  candle.candle.close = valueOrNan(record.close);
  // Langkah 3: Salin OHLC bid.
  candle.candle.bid_open = valueOrNan(record.bid_open);
  candle.candle.bid_high = valueOrNan(record.bid_high);
  candle.candle.bid_low = valueOrNan(record.bid_low);
  candle.candle.bid_close = valueOrNan(record.bid_close);
  // Langkah 4: Salin OHLC ask.
  candle.candle.ask_open = valueOrNan(record.ask_open);
  candle.candle.ask_high = valueOrNan(record.ask_high);
  candle.candle.ask_low = valueOrNan(record.ask_low);
  candle.candle.ask_close = valueOrNan(record.ask_close);
  // Langkah 5: Salin volume dan petakan tipe volume.
  candle.candle.volume = valueOrNan(record.volume);
  candle.candle.volume_type = volumeType(record.volume_type);
  // Langkah 6: Salin timestamp string, timestamp mikrodetik, dan id.
  copyTimestamp(candle.timestamp, record.price_date);
  candle.timestamp_micros = timestampMicros(record.price_date);
  candle.id = record.id;
  // Langkah 7: Kembalikan candle hasil konversi.
  return candle;
}

NkbBacktestCashFlow toCashFlow(const CashFlowRecord &record) {
  // Langkah 1: Cash flow untuk backtest wajib memiliki ex-date.
  if (!record.ex_date) {
    throw std::runtime_error("Cash-flow data selected for a backtest must have an ex-date.");
  }
  // Langkah 2: Inisialisasi struct cash flow.
  NkbBacktestCashFlow cash_flow{};
  // Langkah 3: Salin id dan petakan event type.
  cash_flow.id = static_cast<std::int64_t>(record.id);
  cash_flow.event_type = record.event_type == "dividend_adjustment" ? 1 : 0;
  // Langkah 4: Petakan status cash flow.
  cash_flow.status = record.status == "confirmed" ? 1
                     : record.status == "paid" ? 2
                                               : 0;
  // Langkah 5: Tandai ex-date tersedia dan konversi timestamp terkait.
  cash_flow.has_ex_date = 1;
  cash_flow.ex_date_timestamp_micros = timestampMicros(*record.ex_date);
  cash_flow.available_timestamp_micros = timestampMicros(record.available_at);
  // Langkah 6: Salin amount per unit.
  cash_flow.amount_per_unit = record.amount_per_unit;
  // Langkah 7: Kembalikan cash flow hasil konversi.
  return cash_flow;
}

std::string two_years_before(const std::string &timestamp) {
  // Langkah 1: Validasi panjang timestamp.
  if (timestamp.size() < 19) {
    throw std::runtime_error("The backtest start timestamp is invalid.");
  }
  // Langkah 2: Parse timestamp "YYYY-MM-DD HH:MM:SS".
  std::tm parsed{};
  std::istringstream input(timestamp.substr(0, 19));
  input >> std::get_time(&parsed, "%Y-%m-%d %H:%M:%S");
  if (input.fail()) {
    throw std::runtime_error("The backtest start timestamp is invalid.");
  }
  // Langkah 3: Kurangi dua tahun.
  parsed.tm_year -= 2;
  // Langkah 4: Tangani 29 Februari saat tahun hasil bukan tahun kabisat.
  if (parsed.tm_mon == 1 && parsed.tm_mday == 29) {
    parsed.tm_mday = 28;
  }
  // Langkah 5: Format ulang ke string timestamp.
  std::array<char, 20> output{};
  if (std::strftime(output.data(), output.size(), "%Y-%m-%d %H:%M:%S",
                    &parsed) == 0) {
    throw std::runtime_error("The backtest start timestamp is out of range.");
  }
  // Langkah 6: Kembalikan string hasil.
  return output.data();
}

std::int64_t add_seconds(std::int64_t timestamp, std::uint64_t seconds) {
  // Langkah 1: Definisikan jumlah mikrodetik per detik.
  constexpr auto micros_per_second = std::int64_t{1'000'000};
  // Langkah 2: Cek overflow sebelum penambahan.
  if (seconds > static_cast<std::uint64_t>(
                    (std::numeric_limits<std::int64_t>::max() - timestamp) /
                    micros_per_second)) {
    throw std::overflow_error("A News impact window is out of range.");
  }
  // Langkah 3: Kembalikan timestamp + durasi dalam mikrodetik.
  return timestamp + static_cast<std::int64_t>(seconds) * micros_per_second;
}

// === Candle loading ===

struct CandleWindow {
  std::vector<NkbBacktestInputCandle> candles;
  std::size_t in_range_count{};
};

template <typename Database>
CandleWindow load_candles(ormpp::dbng<Database> &database,
                          std::uint64_t market_pair_id,
                          std::uint64_t timeframe_type_id,
                          const std::string &from, const std::string &to) {
  // Langkah 1: Ambil maksimal 200 candle warm-up sebelum rentang `from`.
  auto warmup = database
                    .select(ormpp::all)
                    .template from<MarketPriceRecord>()
                    .where(ormpp::col(&MarketPriceRecord::pair_id) ==
                               market_pair_id &&
                           ormpp::col(&MarketPriceRecord::timeframe_type_id) ==
                               timeframe_type_id &&
                           ormpp::col(&MarketPriceRecord::price_date) < from)
                    .order_by(ormpp::col(&MarketPriceRecord::price_date).desc(),
                              ormpp::col(&MarketPriceRecord::id).desc())
                    .limit(200)
                    .collect();
  // Langkah 2: Cek error query warm-up.
  throwOnQueryError(database, "loading related-pair warm-up candles");
  // Langkah 3: Balik urutan warm-up agar menjadi kronologis ascending.
  std::reverse(warmup.begin(), warmup.end());

  // Langkah 4: Ambil candle dalam rentang `from` sampai `to`.
  auto ranged = database
                    .select(ormpp::all)
                    .template from<MarketPriceRecord>()
                    .where(ormpp::col(&MarketPriceRecord::pair_id) ==
                               market_pair_id &&
                           ormpp::col(&MarketPriceRecord::timeframe_type_id) ==
                               timeframe_type_id &&
                           ormpp::col(&MarketPriceRecord::price_date) >= from &&
                           ormpp::col(&MarketPriceRecord::price_date) <= to)
                    .order_by(ormpp::col(&MarketPriceRecord::price_date).asc(),
                              ormpp::col(&MarketPriceRecord::id).asc())
                    .collect();
  // Langkah 5: Cek error query candle rentang utama.
  throwOnQueryError(database, "loading related-pair candles");

  // Langkah 6: Siapkan hasil dan simpan jumlah candle dalam rentang.
  CandleWindow result{};
  result.in_range_count = ranged.size();
  result.candles.reserve(warmup.size() + ranged.size());
  // Langkah 7: Konversi dan tambahkan candle warm-up.
  for (const auto &record : warmup) {
    result.candles.push_back(toCandle(record));
  }
  // Langkah 8: Konversi dan tambahkan candle dalam rentang.
  for (const auto &record : ranged) {
    result.candles.push_back(toCandle(record));
  }
  // Langkah 9: Kembalikan window candle.
  return result;
}

// === Phase supporting functions (called by BacktestDataRepository::load) ===

// ── METADATA ──
template <typename Database>
void load_contract_metadata(ormpp::dbng<Database> &database,
                            std::uint64_t market_pair_id,
                            std::uint64_t timeframe_type_id,
                            MarketDataSnapshot &snapshot) {
  // Langkah 1: Ambil data market pair berdasarkan id.
  const auto pair_rows =
      database
          .select(ormpp::all)
          .template from<MarketPairRecord>()
          .where(ormpp::col(&MarketPairRecord::id) == market_pair_id)
          .limit(1)
          .collect();
  // Langkah 2: Cek error query market pair.
  throwOnQueryError(database, "loading market-pair contract data");
  // Langkah 3: Pastikan market pair ditemukan.
  if (pair_rows.empty()) {
    throw std::runtime_error("The requested market pair does not exist.");
  }
  const auto &pair = pair_rows.front();

  // Langkah 4: Ambil nama timeframe berdasarkan id.
  const auto timeframe_rows =
      database
          .select(ormpp::all)
          .template from<TimeframeRecord>()
          .where(ormpp::col(&TimeframeRecord::id) == timeframe_type_id)
          .limit(1)
          .collect();
  // Langkah 5: Cek error query timeframe.
  throwOnQueryError(database, "loading timeframe name");
  // Langkah 6: Pastikan timeframe ditemukan.
  if (timeframe_rows.empty()) {
    throw std::runtime_error("The requested timeframe does not exist.");
  }

  // Langkah 7: Isi base, quote, dan nama timeframe ke snapshot.
  snapshot.base = pair.base;
  snapshot.quote = pair.quote;
  snapshot.timeframe_name = timeframe_rows.front().name;
  // Langkah 8: Set quantity unit default "units" dan validasi nilai yang didukung.
  snapshot.quantity_unit = pair.quantity_unit.value_or("units");
  if (snapshot.quantity_unit != "units" &&
      snapshot.quantity_unit != "contract" &&
      snapshot.quantity_unit != "lot") {
    throw InvalidContractSpecification(
        "The market pair has an unsupported quantity unit.");
  }
  // Langkah 9: Validasi dan isi spesifikasi kontrak wajib.
  snapshot.contract_size = required(pair.contract_size, "contract size");
  snapshot.tick_size = required(pair.tick_size, "tick size");
  snapshot.tick_value = required(pair.tick_value, "tick value");
  snapshot.minimum_quantity =
      required(pair.minimum_quantity, "minimum quantity");
  snapshot.quantity_step = required(pair.quantity_step, "quantity step");
  snapshot.initial_margin_rate =
      required(pair.initial_margin_rate, "initial margin rate");
}

// ── CANDLES ──
template <typename Database>
void load_primary_candles(ormpp::dbng<Database> &database,
                          std::uint64_t market_pair_id,
                          std::uint64_t timeframe_type_id,
                          const std::string &from, const std::string &to,
                          MarketDataSnapshot &snapshot) {
  // Langkah 1: Muat candle warm-up dan candle dalam rentang.
  auto window = load_candles(database, market_pair_id, timeframe_type_id, from,
                             to);
  // Langkah 2: Pindahkan candle ke snapshot.
  snapshot.candles = std::move(window.candles);
  // Langkah 3: Pastikan ada candle dalam rentang yang dipilih.
  if (window.in_range_count == 0) {
    throw NoMarketData(
        "No market price candles were found in the selected date range.");
  }
}

// ── RELATED PAIRS ──
// Mengembalikan `context_pair_ids` = primary pair + semua related pair,
// terurut dan terdeduplikasi.
template <typename Database>
std::vector<std::uint64_t> load_related_pairs(
    ormpp::dbng<Database> &database, std::uint64_t market_pair_id,
    std::uint64_t timeframe_type_id, const std::string &from,
    const std::string &to, MarketDataSnapshot &snapshot) {
  // Langkah 1: Inisialisasi context pair dengan primary pair.
  std::vector<std::uint64_t> context_pair_ids{market_pair_id};

  // Langkah 2: Ambil konfigurasi link related pair untuk primary pair.
  const auto related_links =
      database
          .select(ormpp::all)
          .template from<RelatedPairLink>()
          .where(ormpp::col(&RelatedPairLink::market_pair_id) == market_pair_id)
          .order_by(ormpp::col(&RelatedPairLink::related_market_pair_id).asc())
          .collect();
  // Langkah 3: Cek error query konfigurasi related pair.
  throwOnQueryError(database, "loading related-pair configuration");

  // Langkah 4: Siapkan kapasitas vector related pair.
  snapshot.related_pairs.reserve(related_links.size());
  // Langkah 5: Iterasi setiap link related pair.
  for (const auto &link : related_links) {
    // Langkah 5a: Ambil metadata market pair related.
    const auto related_pair_rows =
        database
            .select(ormpp::all)
            .template from<RelatedMarketPairRecord>()
            .where(ormpp::col(&RelatedMarketPairRecord::id) ==
                   link.related_market_pair_id)
            .limit(1)
            .collect();
    // Langkah 5b: Cek error query metadata related pair.
    throwOnQueryError(database, "loading related-pair metadata");
    // Langkah 5c: Lewati link jika metadata pair related tidak ditemukan.
    if (related_pair_rows.empty()) {
      continue;
    }
    // Langkah 5d: Tentukan timeframe related pair, fallback ke timeframe utama.
    const auto related_timeframe_id =
        link.timeframe_type_id.value_or(timeframe_type_id);
    // Langkah 5e: Muat candle related pair.
    auto candles = load_candles(database, link.related_market_pair_id,
                                related_timeframe_id, from, to);
    // Langkah 5f: Tambahkan related pair dan candle-nya ke snapshot.
    snapshot.related_pairs.push_back({
        link.related_market_pair_id,
        related_timeframe_id,
        related_pair_rows.front().base,
        related_pair_rows.front().quote,
        std::move(candles.candles),
    });
    // Langkah 5g: Tambahkan id related pair ke context pair ids.
    context_pair_ids.push_back(link.related_market_pair_id);
  }

  // Langkah 6: Urutkan dan deduplikasi context pair ids.
  std::sort(context_pair_ids.begin(), context_pair_ids.end());
  context_pair_ids.erase(
      std::unique(context_pair_ids.begin(), context_pair_ids.end()),
      context_pair_ids.end());
  // Langkah 7: Kembalikan context pair ids.
  return context_pair_ids;
}

// ── FUNDAMENTALS ──
template <typename Database>
void load_fundamentals(ormpp::dbng<Database> &database,
                       const std::vector<std::uint64_t> &context_pair_ids,
                       const std::string &from, const std::string &to,
                       MarketDataSnapshot &snapshot) {
  // Langkah 1: Definisikan query point-in-time Fundamental.
  constexpr std::string_view fundamental_query =
      "SELECT contents.id AS id, contents.fundamental_id AS fundamental_id, "
      "related.pair_id AS market_pair_id, fundamentals.name AS fundamental_name, "
      "fundamentals.category AS category, contents.code AS code, "
      "contents.name AS name, contents.value AS value_json, "
      "contents.datetime AS datetime, contents.released_at AS released_at "
      "FROM fundamental_related AS related "
      "INNER JOIN fundamental_contents AS contents "
      "ON contents.fundamental_id = related.fundamental_id "
      "INNER JOIN fundamentals ON fundamentals.id = contents.fundamental_id "
      "WHERE related.pair_id = ? AND contents.released_at IS NOT NULL "
      "AND contents.datetime <= ? AND contents.released_at <= ? "
      "AND (contents.released_at >= ? OR (contents.released_at < ? AND "
      "contents.datetime = (SELECT MAX(prior.datetime) "
      "FROM fundamental_contents AS prior "
      "WHERE prior.fundamental_id = contents.fundamental_id "
      "AND prior.code = contents.code AND prior.released_at IS NOT NULL "
      "AND prior.released_at < ?))) "
      "ORDER BY contents.released_at, contents.datetime, contents.id";

  // Langkah 2: Iterasi setiap context pair id.
  for (const auto context_pair_id : context_pair_ids) {
    // Langkah 3: Jalankan query Fundamental untuk pair tersebut.
    const auto records = database.template query_s<FundamentalObservationRecord>(
        std::string(fundamental_query), context_pair_id, to, to, from, from,
        from);
    // Langkah 4: Cek error query Fundamental.
    throwOnQueryError(database, "loading point-in-time Fundamental data");
    // Langkah 5: Iterasi setiap record Fundamental.
    for (const auto &record : records) {
      // Langkah 5a: Konversi datetime dan released_at ke mikrodetik.
      const auto datetime = timestampMicros(record.datetime);
      const auto released_at = timestampMicros(record.released_at);
      // Langkah 5b: Tambahkan observasi Fundamental ke snapshot.
      snapshot.fundamental_observations.push_back({
          record.id,
          record.fundamental_id,
          record.market_pair_id,
          record.fundamental_name,
          record.category.value_or(""),
          record.code,
          record.name,
          record.value_json,
          datetime,
          released_at,
          std::max(datetime, released_at),
      });
    }
  }

  // Langkah 6: Urutkan observasi berdasarkan waktu terlihat dan identitas record.
  std::stable_sort(snapshot.fundamental_observations.begin(),
                   snapshot.fundamental_observations.end(),
                   [](const auto &left, const auto &right) {
                     // Langkah 6a: Bandingkan tuple kunci secara leksikografis.
                     return std::tie(left.visible_at_timestamp_micros,
                                     left.market_pair_id, left.fundamental_id,
                                     left.code, left.datetime_timestamp_micros,
                                     left.released_at_timestamp_micros) <
                            std::tie(right.visible_at_timestamp_micros,
                                     right.market_pair_id, right.fundamental_id,
                                     right.code, right.datetime_timestamp_micros,
                                     right.released_at_timestamp_micros);
                   });
}

// ── NEWS ──
template <typename Database>
void load_news(ormpp::dbng<Database> &database,
               const std::vector<std::uint64_t> &context_pair_ids,
               const std::string &from, const std::string &to,
               MarketDataSnapshot &snapshot) {
  // Langkah 1: Definisikan query point-in-time News.
  constexpr std::string_view news_query =
      "SELECT items.id AS id, impacts.market_pair_id AS market_pair_id, "
      "items.source AS source, items.title AS title, items.content AS content, "
      "items.published_at AS published_at, items.available_at AS available_at, "
      "impacts.relevance_score AS relevance_score, "
      "impacts.impact_score AS impact_score, "
      "impacts.impact_lag_seconds AS impact_lag_seconds, "
      "impacts.impact_duration_seconds AS impact_duration_seconds, "
      "impacts.confidence_score AS confidence_score, "
      "impacts.assessment_method AS assessment_method "
      "FROM news_market_pair_impacts AS impacts "
      "INNER JOIN news_items AS items ON items.id = impacts.news_item_id "
      "WHERE impacts.market_pair_id = ? AND items.available_at <= ? "
      "AND items.published_at >= ? AND items.published_at <= ? "
      "ORDER BY items.available_at, items.published_at, items.id";

  // Langkah 2: Hitung batas publikasi News paling awal, yaitu dua tahun sebelum `from`.
  const auto earliest_news_publication = two_years_before(from);
  // Langkah 3: Iterasi setiap context pair id.
  for (const auto context_pair_id : context_pair_ids) {
    // Langkah 4: Jalankan query News untuk pair tersebut.
    const auto records = database.template query_s<NewsItemRecord>(
        std::string(news_query), context_pair_id, to, earliest_news_publication,
        to);
    // Langkah 5: Cek error query News.
    throwOnQueryError(database, "loading point-in-time News data");
    // Langkah 6: Iterasi setiap record News.
    for (const auto &record : records) {
      // Langkah 6a: Konversi waktu publikasi dan ketersediaan ke mikrodetik.
      const auto published_at = timestampMicros(record.published_at);
      const auto available_at = timestampMicros(record.available_at);
      // Langkah 6b: Hitung awal dan akhir window dampak News.
      const auto impact_starts_at =
          add_seconds(published_at, record.impact_lag_seconds);
      const auto impact_ends_at =
          add_seconds(impact_starts_at, record.impact_duration_seconds);
      // Langkah 6c: Tambahkan item News ke snapshot.
      snapshot.news_items.push_back({
          record.id,
          record.market_pair_id,
          record.source,
          record.title,
          record.content,
          published_at,
          available_at,
          impact_starts_at,
          impact_ends_at,
          record.relevance_score,
          record.impact_score,
          record.confidence_score,
          record.assessment_method,
      });
    }
  }

  // Langkah 7: Urutkan News berdasarkan waktu tersedia, waktu publikasi, dan id.
  std::stable_sort(snapshot.news_items.begin(), snapshot.news_items.end(),
                   [](const auto &left, const auto &right) {
                     // Langkah 7a: Bandingkan tuple kunci secara leksikografis.
                     return std::tie(left.available_at_timestamp_micros,
                                     left.published_at_timestamp_micros,
                                     left.id) <
                            std::tie(right.available_at_timestamp_micros,
                                     right.published_at_timestamp_micros,
                                     right.id);
                   });
}

// ── CASH FLOWS ──
// Memuat semua cash-flow event dari context pair ids, mengisi
// `strategy_cash_flows` (context) dan, bila `include_cash_flows` dan cocok
// filter, `cash_flows` (trading dividend adjustment).
template <typename Database>
void load_cash_flows(ormpp::dbng<Database> &database,
                     const std::vector<std::uint64_t> &context_pair_ids,
                     std::uint64_t market_pair_id, const std::string &from,
                     const std::string &to, bool include_cash_flows,
                     MarketDataSnapshot &snapshot) {
  // Langkah 1: Iterasi setiap context pair id.
  for (const auto context_pair_id : context_pair_ids) {
    // Langkah 2: Ambil cash-flow event point-in-time untuk pair tersebut.
    const auto cash_flow_records =
        database
            .select(ormpp::all)
            .template from<CashFlowRecord>()
            .where(ormpp::col(&CashFlowRecord::market_pair_id) ==
                       context_pair_id &&
                   ormpp::col(&CashFlowRecord::available_at) <= to &&
                   ormpp::col(&CashFlowRecord::status) != "cancelled" &&
                   (ormpp::col(&CashFlowRecord::available_at) >= from ||
                    (ormpp::col(&CashFlowRecord::ex_date).not_null() &&
                     ormpp::col(&CashFlowRecord::ex_date) >= from)))
            .order_by(ormpp::col(&CashFlowRecord::available_at).asc(),
                      ormpp::col(&CashFlowRecord::ex_date).asc(),
                      ormpp::col(&CashFlowRecord::id).asc())
            .collect();
    // Langkah 3: Cek error query cash-flow.
    throwOnQueryError(database, "loading point-in-time cash-flow events");

    // Langkah 4: Reservasi kapasitas strategy cash flows.
    snapshot.strategy_cash_flows.reserve(snapshot.strategy_cash_flows.size() +
                                         cash_flow_records.size());
    // Langkah 5: Iterasi setiap record cash flow.
    for (const auto &record : cash_flow_records) {
      // Langkah 5a: Tambahkan event ke strategy cash flows dengan timestamp opsional.
      snapshot.strategy_cash_flows.push_back({
          static_cast<std::int64_t>(record.id),
          context_pair_id,
          record.event_type,
          record.status,
          record.announced_at ? std::optional<std::int64_t>{
                       timestampMicros(*record.announced_at)}
                    : std::nullopt,
          record.ex_date
              ? std::optional<std::int64_t>{timestampMicros(*record.ex_date)}
              : std::nullopt,
          record.record_date
              ? std::optional<std::int64_t>{
                    timestampMicros(*record.record_date)}
              : std::nullopt,
          record.payable_at
              ? std::optional<std::int64_t>{
                    timestampMicros(*record.payable_at)}
              : std::nullopt,
          timestampMicros(record.available_at),
          std::max(timestampMicros(record.available_at),
                   record.announced_at
                       ? timestampMicros(*record.announced_at)
                       : timestampMicros(record.available_at)),
          record.amount_per_unit,
          record.source.value_or(""),
      });
      // Langkah 5b: Jika diminta dan cocok filter, tambahkan ke cash_flows trading.
      if (include_cash_flows && context_pair_id == market_pair_id &&
          record.event_type == "dividend_adjustment" && record.ex_date &&
          *record.ex_date >= from && *record.ex_date <= to) {
        snapshot.cash_flows.push_back(toCashFlow(record));
      }
    }
  }

  // Langkah 6: Urutkan strategy cash flows berdasarkan waktu terlihat, pair, dan id.
  std::stable_sort(snapshot.strategy_cash_flows.begin(),
                   snapshot.strategy_cash_flows.end(),
                   [](const auto &left, const auto &right) {
                     // Langkah 6a: Bandingkan tuple kunci secara leksikografis.
                     return std::tie(left.visible_at_timestamp_micros,
                                     left.market_pair_id, left.id) <
                            std::tie(right.visible_at_timestamp_micros,
                                     right.market_pair_id, right.id);
                   });
}

} // namespace

// === Public entry ===

template <typename Database>
BacktestDataRepository<Database>::BacktestDataRepository(
    ormpp::dbng<Database> &database)
    // Langkah 1: Simpan referensi database untuk digunakan oleh repository.
    : database_(database) {}

template <typename Database>
MarketDataSnapshot BacktestDataRepository<Database>::load(
    std::uint64_t market_pair_id, std::uint64_t timeframe_type_id,
    const std::string &from, const std::string &to,
    bool include_cash_flows) const {
  // Langkah 1: Validasi parameter query market-data.
  if (market_pair_id == 0 || timeframe_type_id == 0 || from.empty() ||
      to.empty() || from > to) {
    throw std::invalid_argument(
        "Native backtest market-data query parameters are invalid.");
  }

  // Langkah 2: Inisialisasi snapshot dan simpan market pair id.
  MarketDataSnapshot snapshot{};
  snapshot.market_pair_id = market_pair_id;

  // ── Phase 1: METADATA ──
  // Langkah 3: Muat metadata kontrak dan timeframe.
  load_contract_metadata(database_, market_pair_id, timeframe_type_id,
                         snapshot);

  // ── Phase 2: CANDLES ──
  // Langkah 4: Muat candle utama beserta warm-up.
  load_primary_candles(database_, market_pair_id, timeframe_type_id, from, to,
                       snapshot);

  // ── Phase 3: RELATED PAIRS ──
  // Langkah 5: Muat related pair dan dapatkan context pair ids.
  const auto context_pair_ids = load_related_pairs(
      database_, market_pair_id, timeframe_type_id, from, to, snapshot);

  // ── Phase 4: FUNDAMENTALS ──
  // Langkah 6: Muat observasi Fundamental point-in-time untuk context pairs.
  load_fundamentals(database_, context_pair_ids, from, to, snapshot);

  // ── Phase 5: NEWS ──
  // Langkah 7: Muat item News point-in-time untuk context pairs.
  load_news(database_, context_pair_ids, from, to, snapshot);

  // ── Phase 6: CASH FLOWS ──
  // Langkah 8: Muat cash flow event dan cash flow trading bila diminta.
  load_cash_flows(database_, context_pair_ids, market_pair_id, from, to,
                  include_cash_flows, snapshot);

  // Langkah 9: Kembalikan snapshot market data.
  return snapshot;
}

// Langkah 1: Eksplisitkan instansiasi template untuk MySQL.
template class BacktestDataRepository<ormpp::mysql>;
#ifdef NIKAIDO_ENABLE_SQLITE_REPOSITORY_TESTS
// Langkah 2: Eksplisitkan instansiasi template untuk SQLite bila test diaktifkan.
template class BacktestDataRepository<ormpp::sqlite>;
#endif

bool connect(ormpp::dbng<ormpp::mysql> &database,
             const DatabaseConnection &connection) {
  // Langkah 1: Validasi pengaturan koneksi MySQL.
  if (connection.host.empty() || connection.database.empty() ||
      connection.port < 1 || connection.port > 65535) {
    throw std::invalid_argument("Native MySQL connection settings are invalid.");
  }
  // Langkah 2: Lakukan koneksi MySQL dengan timeout 5 detik dan port yang diberikan.
  if (!database.connect(connection.host, connection.username,
                        connection.password, connection.database, 5,
                        connection.port)) {
    // Langkah 3: Lempar error bila koneksi gagal.
    throw std::runtime_error("Native MySQL connection failed: " +
                             database.get_last_error());
  }
  // Langkah 4: Kembalikan true bila koneksi berhasil.
  return true;
}

} // namespace nikaido::backtest::repository