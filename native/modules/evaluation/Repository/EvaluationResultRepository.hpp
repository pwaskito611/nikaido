#ifndef NIKAIDO_EVALUATION_REPOSITORY_EVALUATION_RESULT_REPOSITORY_HPP
#define NIKAIDO_EVALUATION_REPOSITORY_EVALUATION_RESULT_REPOSITORY_HPP

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

#include <ormpp/dbng.hpp>

namespace ormpp {
class mysql;
class sqlite;
} // namespace ormpp

namespace nikaido::evaluation::repository {

class NoEvaluationResults : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

class EvaluationResultWorkloadLimitExceeded : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

struct PairResult {
  std::uint64_t id{};
  std::string pair_name;
  std::string result;
};
YLT_REFL(PairResult, id, pair_name, result);

template <typename Database> class EvaluationResultRepository {
public:
  explicit EvaluationResultRepository(
      ormpp::dbng<Database> &database,
      std::size_t maximum_json_bytes = std::numeric_limits<std::size_t>::max());

  std::string load(std::uint64_t run_id, std::uint64_t pair_run_id = 0,
                   bool include_decisions = true) const;

private:
  ormpp::dbng<Database> &database_;
  std::size_t maximum_json_bytes_;
};

extern template class EvaluationResultRepository<ormpp::mysql>;
#ifdef NIKAIDO_ENABLE_SQLITE_REPOSITORY_TESTS
extern template class EvaluationResultRepository<ormpp::sqlite>;
#endif

} // namespace nikaido::evaluation::repository

#endif
