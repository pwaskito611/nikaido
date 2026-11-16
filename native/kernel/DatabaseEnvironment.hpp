// native/kernel/DatabaseEnvironment.hpp
#ifndef NIKAIDO_KERNEL_DATABASEENVIRONMENT_HPP
#define NIKAIDO_KERNEL_DATABASEENVIRONMENT_HPP

#include <expected>
#include <string>

namespace nikaido::kernel {

struct DatabaseEnvironment {
  std::string host;
  std::string username;
  std::string password;
  std::string database;
  unsigned int port{};
};

std::expected<DatabaseEnvironment, std::string> read_database_environment();

} // namespace nikaido::kernel

#endif