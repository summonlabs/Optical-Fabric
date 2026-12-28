// Optical Fabric 1.0.0 - Summon Software Labs
// Contract of the node, its answers, and its client.
#include <chrono>
#include <future>
#include <thread>

#include "contract/contract.hpp"

namespace of = optical_fabric;
using namespace of_test;

namespace {

/// A memory-only node that serves until the end of the case.
class RunningNode {
 public:
  explicit RunningNode(std::size_t max_frame = of::Limits{}.max_frame_payload_bytes)
      : node_(options_with(max_frame)) {
    OF_REQUIRE(node_.start().ok());
    done_ = served_.get_future();
    thread_ = std::thread([this]() {
      (void)node_.serve();
      served_.set_value();
    });
  }
  RunningNode(const RunningNode&) = delete;
  RunningNode& operator=(const RunningNode&) = delete;
  ~RunningNode() {
    node_.stop();
    thread_.join();
  }

  [[nodiscard]] of::FabricClient client(of::Limits limits = {}) const {
    of::ClientOptions options;
    options.port = node_.bound_port();
    options.limits = limits;
    return of::FabricClient(options);
  }
  /// True when serve() returned by itself.
  [[nodiscard]] bool ended() {
    return done_.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
  }

 private:
  [[nodiscard]] static of::NodeOptions options_with(std::size_t max_frame) {
    of::NodeOptions options;
    options.announce = false;
    options.limits.max_frame_payload_bytes = max_frame;
    return options;
  }

  of::FabricNode node_;
  std::promise<void> served_;
  std::future<void> done_;
  std::thread thread_;
};

[[nodiscard]] of::ProtocolMessage message(const std::string& operation, const std::string& id = {}) {
  of::ProtocolMessage request;
  request.operation = operation;
  request.request_id = id;
  return request;
}

}  // namespace

OF_TEST(contract, a_malformed_message_ends_the_connection) {
  const RunningNode node;
  of::FabricClient client = node.client();
  OF_REQUIRE(client.call(message("hello")).ok());
  OF_REQUIRE(client.send(message("not=an-operation", "1")).ok());
  OF_REQUIRE_EQ(client.receive().status.code, of::ErrorCode::Closed);
}

OF_TEST(contract, an_answer_that_does_not_fit_is_a_refusal) {
  const RunningNode node(512);
  of::FabricClient client = node.client();
  const of::Result<of::ProtocolMessage> answer = client.call(message("verify_invariants"));
  OF_REQUIRE(answer.ok());
  OF_REQUIRE_EQ(answer.value.get("status"), std::string("refused"));
  OF_REQUIRE_EQ(client.call(message("hello")).value.get("status"), std::string("ok"));
}

OF_TEST(contract, answers_that_arrive_together_are_all_received) {
  const RunningNode node;
  of::FabricClient client = node.client();
  OF_REQUIRE(client.send(message("hello", "first")).ok());
  OF_REQUIRE(client.send(message("hello", "second")).ok());
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  OF_REQUIRE_EQ(client.receive().value.request_id, std::string("first"));
  OF_REQUIRE_EQ(client.receive().value.request_id, std::string("second"));
}

OF_TEST(contract, a_new_connection_starts_clean) {
  const RunningNode node;
  of::Limits limits;
  limits.max_frame_payload_bytes = 512;
  of::FabricClient client = node.client(limits);
  OF_REQUIRE(!client.call(message("verify_invariants")).ok());
  client.disconnect();
  OF_REQUIRE(client.connect().ok());
  OF_REQUIRE(client.call(message("hello")).ok());
}

OF_TEST(contract, a_shutdown_request_ends_the_node) {
  RunningNode node;
  of::FabricClient client = node.client();
  of::FabricClient idle = node.client();
  OF_REQUIRE(idle.call(message("hello")).ok());
  OF_REQUIRE_EQ(client.call(message("shutdown")).value.get("status"), std::string("ok"));
  OF_REQUIRE(node.ended());
}
