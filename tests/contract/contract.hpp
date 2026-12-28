// Optical Fabric 1.0.0 - Summon Software Labs
// What the contract cases share. Every device and observation is SYNTHETIC.
#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "optical_fabric/client.hpp"
#include "optical_fabric/optical_fabric.hpp"
#include "optical_fabric/protocol.hpp"
#include "optical_fabric/server.hpp"
#include "test_harness.hpp"
#include "test_support.hpp"

namespace of_test {

inline constexpr std::uint64_t kLast = std::numeric_limits<std::uint64_t>::max();

[[nodiscard]] inline of::FabricOptions stored(const std::filesystem::path& path) {
  of::FabricOptions options;
  options.store_path = path;
  return options;
}

[[nodiscard]] inline std::string bytes_of(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  OF_REQUIRE(stream.good());
  return std::string((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
}

inline void write_bytes(const std::filesystem::path& path, const std::string& bytes) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  OF_REQUIRE(stream.good());
}

/// One request through the surface that the node and the tests share.
[[nodiscard]] inline of::ProtocolMessage ask(
    of::OpticalFabric& fabric, const std::string& operation,
    std::vector<std::pair<std::string, std::string>> fields = {}) {
  of::ProtocolMessage request;
  request.operation = operation;
  request.request_id = "contract";
  request.fields = std::move(fields);
  return of::dispatch_request(fabric, request);
}

[[nodiscard]] inline of::ControllerId controller(const std::string& name) {
  return of::derive_named_id<of::ControllerId>("controller", name);
}

[[nodiscard]] inline of::AuthorityRequest authority_request(const std::string& holder,
                                                            of::AuthorityScope scope,
                                                            std::uint64_t lease) {
  of::AuthorityRequest request;
  request.attempt = of::generate_attempt_id();
  request.holder = controller(holder);
  request.scope = scope;
  request.lease_ticks = lease;
  return request;
}

[[nodiscard]] inline of::ConnectivityId submit(Session& session, const of::ConnectivityIntent& intent) {
  const of::IntentSubmission submitted = session.fabric->submit_intent(intent);
  OF_REQUIRE_MSG(submitted.outcome == of::IntentOutcome::Accepted, submitted.refusal.detail);
  return submitted.connectivity;
}

/// The same line in the other direction: another path over the same resources.
[[nodiscard]] inline of::ConnectivityIntent opposite(const Session& session, const std::string& name) {
  of::ConnectivityIntent intent = make_intent(session.fixture, name);
  std::swap(intent.source_port, intent.destination_port);
  return intent;
}

[[nodiscard]] inline of::ValidateRequest validation(const Session& session, of::ConnectivityId id) {
  return of::ValidateRequest{of::generate_attempt_id(), id, session.token};
}

inline void validate(Session& session, of::ConnectivityId id) {
  const of::ValidationResult result = session.fabric->validate(validation(session, id));
  OF_REQUIRE_MSG(result.outcome == of::OutcomeCode::Applied, result.refusal.detail);
}

[[nodiscard]] inline of::ReservationResult reserve(Session& session, of::ConnectivityId id,
                                                   std::uint64_t ttl) {
  return session.fabric->reserve(
      of::ReservationRequest{of::generate_attempt_id(), id, session.token, ttl});
}

[[nodiscard]] inline of::ActivationResult begin(Session& session, of::ConnectivityId id) {
  return session.fabric->begin_activation(
      of::ActivationRequest{of::generate_attempt_id(), id, session.token});
}

/// Submitted, validated and reserved.
[[nodiscard]] inline of::ConnectivityId reserved(Session& session, const std::string& name,
                                                 std::uint64_t ttl) {
  const of::ConnectivityId id = submit(session, make_intent(session.fixture, name));
  validate(session, id);
  OF_REQUIRE(reserve(session, id, ttl).outcome == of::OutcomeCode::Applied);
  return id;
}

}  // namespace of_test
