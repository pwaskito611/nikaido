#ifndef NIKAIDO_BACKTEST_REPOSITORY_BACKTEST_RESULT_REPOSITORY_HPP
#define NIKAIDO_BACKTEST_REPOSITORY_BACKTEST_RESULT_REPOSITORY_HPP

#include <cstdint>
#include <string>

#include <ormpp/dbng.hpp>

namespace ormpp {
class mysql;
}

namespace nikaido::backtest::repository {

class BacktestResultRepository {
public:
  explicit BacktestResultRepository(ormpp::dbng<ormpp::mysql> &database);

  void record_success(std::uint64_t pair_run_id,
                     const std::string &serialized_result) const;

private:
  ormpp::dbng<ormpp::mysql> &database_;
};

} // namespace nikaido::backtest::repository

#endif