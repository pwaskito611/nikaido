#include "modules/evaluation/Process/PersistedEvaluationPage.hpp"

#include <iguana/json_reader.hpp>

#include <cassert>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace {

std::string fixture() {
  std::string json =
      R"json({"pair_runs":[{"pair_name":"EUR/USD","result":{"pair":"EUR/USD","initial_capital":1000,"ending_capital":1060,"timeframe":"1h","from":"2026-10-12 00:00:00","to":"2026-10-13 00:00:00","execution_config":{"trade_costs":{"enabled":true,"components":{"commission":{"enabled":true}}}},"results":[)json";
  for (int index = 0; index < 120; ++index) {
    if (index != 0)
      json.push_back(',');
    const auto hour = std::to_string(index / 60);
    const auto minute = std::to_string(index % 60);
    json += "{\"candle\":{\"price_date\":\"2026-10-12 0";
    json += hour;
    json.push_back(':');
    json += minute.size() == 1 ? "0" : "";
    json += minute;
    json += ":00\"},\"pair\":\"EUR/USD\",\"signal\":\"none\"}";
  }
  json += R"json(],"order_history":[)json";
  for (int index = 0; index < 60; ++index) {
    if (index != 0)
      json.push_back(',');
    json += "{\"id\":" + std::to_string(index + 1) +
            ",\"pair\":\"EUR/"
            "USD\",\"signal\":\"long\",\"open_date\":\"2026-10-12 01:00:00\","
            "\"close_date\":\"2026-10-12 02:00:00\",\"profit_loss\":1,"
            "\"realized_profit_loss\":1,\"capital_after_close\":" +
            std::to_string(1001 + index) +
            ",\"trade_costs\":{\"commission\":0.5},"
            "\"portfolio_entry_rejected\":false,\"exit_fills\":["
            "{\"date\":\"2026-10-12 01:30:00\",\"capital_after\":1000,"
            "\"fill_payload\":\"discard\"},"
            "{\"date\":\"2026-10-12 02:00:00\",\"capital_after\":1001,"
            "\"fill_payload\":\"discard\"}]}";
  }
  json += R"json(],"cash_flows":[]}}]})json";
  return json;
}

const iguana::jvalue *member(const iguana::jvalue &value,
                             const std::string &key) {
  if (!value.is_object())
    return nullptr;
  const auto &fields = std::get<iguana::jobject>(value);
  const auto found = fields.find(key);
  return found == fields.end() ? nullptr : &found->second;
}

std::size_t count_points(const std::string &points) {
  std::size_t count = points.empty() ? 0 : 1;
  for (const auto character : points) {
    if (character == ' ')
      ++count;
  }
  return count;
}

double number(const iguana::jvalue &value, const std::string &key) {
  const auto *field = member(value, key);
  assert(field != nullptr && field->is_number());
  return field->is_int() ? static_cast<double>(field->get<int>())
                         : field->get<double>();
}

void returns_bounded_rows_native_summaries_and_downsampled_chart() {
  const auto response = nikaido::evaluation::build_persisted_evaluation_page(
      fixture(), 2, 50, 0, 1);
  iguana::jvalue parsed;
  iguana::parse(parsed, response);

  const auto *result = member(parsed, "result");
  assert(result != nullptr);
  assert(member(*result, "results") == nullptr);
  assert(member(*result, "order_history") == nullptr);
  assert(number(parsed, "opened_order_count") == 60);
  assert(number(parsed, "closed_order_count") == 60);
  assert(number(parsed, "evaluated_candle_count") == 120);
  assert(number(parsed, "total_additional_trade_costs") == 30.0);

  const auto *orders = member(parsed, "orders");
  const auto *decisions = member(parsed, "decisions");
  assert(orders != nullptr && decisions != nullptr);
  assert(number(*orders, "total") == 60);
  assert(member(*orders, "data")->get<iguana::jarray>().size() == 10);
  assert(number(*decisions, "total") == 120);
  assert(number(*decisions, "current_page") == 2);
  assert(member(*decisions, "data")->get<iguana::jarray>().size() == 50);

  const auto *chart = member(parsed, "capital_chart");
  assert(chart != nullptr);
  assert(count_points(member(*chart, "points")->get<std::string>()) <= 50);
  assert(number(*member(parsed, "cluster_analysis"), "orders") == 60);
}

void rejects_unbounded_page_options() {
  bool rejected = false;
  try {
    (void)nikaido::evaluation::build_persisted_evaluation_page(fixture(), 1, 51,
                                                               0, 1);
  } catch (const std::invalid_argument &) {
    rejected = true;
  }
  assert(rejected);
}

void compacts_order_rows_and_keeps_only_the_last_exit_fill() {
  const auto response = nikaido::evaluation::build_persisted_evaluation_page(
      fixture(), 1, 10, 0, 1);
  iguana::jvalue parsed;
  iguana::parse(parsed, response);

  const auto *orders = member(parsed, "orders");
  const auto data = member(*orders, "data")->get<iguana::jarray>();
  assert(data.size() == 10);
  const auto *fills = member(data.front(), "exit_fills");
  assert(fills != nullptr && fills->is_array());
  const auto exit_fills = fills->get<iguana::jarray>();
  const auto &last_fill = exit_fills.front();
  assert(member(last_fill, "date") != nullptr);
  assert(number(last_fill, "capital_after") == 1001.0);
  assert(member(last_fill, "fill_payload") == nullptr);
  assert(member(data.front(), "entry_fills") == nullptr);
}

void selects_cluster_details_and_summary_in_native_code() {
  const auto response = nikaido::evaluation::build_persisted_evaluation_page(
      fixture(), 1, 50, 2, 2);
  iguana::jvalue parsed;
  iguana::parse(parsed, response);

  const auto *orders = member(parsed, "orders");
  const auto *decisions = member(parsed, "decisions");
  assert(number(*orders, "total") == 60);
  assert(number(*decisions, "total") == 60);
  assert(number(*member(parsed, "cluster_analysis"), "orders") == 60);
  assert(count_points(member(*member(parsed, "capital_chart"), "points")
                          ->get<std::string>()) == 50);
}

} // namespace

int main() {
  returns_bounded_rows_native_summaries_and_downsampled_chart();
  rejects_unbounded_page_options();
  compacts_order_rows_and_keeps_only_the_last_exit_fill();
  selects_cluster_details_and_summary_in_native_code();
}
