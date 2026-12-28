// Optical Fabric 1.0.0 - Summon Software Labs
// Contract of the shipped control-plane node as a process of its own.
#include "contract/contract.hpp"

namespace of = optical_fabric;
using namespace of_test;

namespace {

constexpr std::uint32_t kBudgetMs = 15000;

[[nodiscard]] std::unique_ptr<ChildProcess> start_node(std::vector<std::string> arguments) {
  ChildProcessOptions options;
  options.executable = std::filesystem::path(OF_NODE_EXE);
  options.arguments = std::move(arguments);
  return std::make_unique<ChildProcess>(options);
}

}  // namespace

OF_TEST(contract, a_port_that_does_not_exist_is_refused) {
  const TempDirectory directory;
  for (const char* port : {"70000", "12x"}) {
    const auto node = start_node({"--store", directory.file("fabric.store").string(), "--port", port});
    const std::optional<int> status = node->try_wait(kBudgetMs);
    OF_REQUIRE(status.has_value());
    OF_REQUIRE_EQ(*status, 2);
  }
}

OF_TEST(contract, the_node_names_its_store_and_ends_on_request) {
  const TempDirectory directory;
  const std::string store = directory.file("fabric.store").string();
  const auto node = start_node({"--store", store, "--port", "0"});
  const std::optional<std::string> line = node->try_read_line(kBudgetMs);
  OF_REQUIRE(line.has_value());
  OF_REQUIRE_MSG(line->find("store=" + store) != std::string::npos, *line);
  of::ClientOptions options;
  options.port = static_cast<std::uint16_t>(std::stoul(line->substr(line->find("port=") + 5)));
  of::FabricClient client(options);
  of::ProtocolMessage shutdown;
  shutdown.operation = "shutdown";
  OF_REQUIRE(client.call(shutdown).ok());
  const std::optional<int> status = node->try_wait(kBudgetMs);
  OF_REQUIRE(status.has_value());
  OF_REQUIRE_EQ(*status, 0);
}
