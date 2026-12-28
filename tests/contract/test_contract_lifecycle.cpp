// Optical Fabric 1.0.0 - Summon Software Labs
// Contract of attempts, reservations, claims, and refusals.
#include "contract/contract.hpp"

namespace of = optical_fabric;
using namespace of_test;

namespace {

[[nodiscard]] of::HealthReport health(const Session& session, of::ConnectivityId id,
                                      std::string detail = {}) {
  of::HealthReport report;
  report.attempt = of::generate_attempt_id();
  report.connectivity = id;
  report.authority = session.token;
  report.detail = std::move(detail);
  return report;
}

[[nodiscard]] of::ConnectivityId only_object(const Session& session) {
  const std::vector<of::ConnectivityView> objects = session.fabric->connectivity_objects();
  OF_REQUIRE_EQ(objects.size(), 1u);
  return objects.front().id;
}

[[nodiscard]] std::size_t expiry_reports(const Session& session) {
  return session.fabric->diagnose(of::DiagnosticQuery{}).count_of(of::DiagnosticKind::ReservationExpiry);
}

}  // namespace

OF_TEST(contract, a_conflicting_reuse_keeps_the_first_answer) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "reuse");
  const of::ConnectivityId id = submit(*session, make_intent(session->fixture, "reuse"));
  const of::ValidateRequest first = validation(*session, id);
  OF_REQUIRE_EQ(session->fabric->validate(first).outcome, of::OutcomeCode::Applied);
  of::ValidateRequest other = first;
  other.connectivity = of::derive_named_id<of::ConnectivityId>("connectivity", "other");
  OF_REQUIRE_EQ(session->fabric->validate(other).refusal.code, of::RefusalCode::AttemptConflict);
  OF_REQUIRE_EQ(session->fabric->validate(first).outcome, of::OutcomeCode::IdempotentReplay);
}

OF_TEST(contract, a_replayed_commit_tells_the_state) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "again");
  const of::ConnectivityId id = reserved(*session, "again", 100);
  const of::ActivationResult began = begin(*session, id);
  const of::CommitRequest commit{of::generate_attempt_id(), id, session->token, began.activation_digest};
  const of::ActivationResult first = session->fabric->commit_activation(commit);
  OF_REQUIRE_EQ(first.state, of::ConnectivityState::Active);
  const of::ActivationResult again = session->fabric->commit_activation(commit);
  OF_REQUIRE_EQ(again.outcome, of::OutcomeCode::IdempotentReplay);
  OF_REQUIRE_EQ(again.state, of::ConnectivityState::Active);
  OF_REQUIRE_EQ(again.generation, first.generation);
  OF_REQUIRE_EQ(again.activated_tick, first.activated_tick);
}

OF_TEST(contract, a_lease_that_ran_out_holds_nothing) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "lapse");
  (void)reserved(*session, "lapse", 10);
  const of::ConnectivityId other = submit(*session, opposite(*session, "lapse-opposite"));
  validate(*session, other);
  OF_REQUIRE_EQ(reserve(*session, other, 10).refusal.code, of::RefusalCode::ConflictingClaim);
  OF_REQUIRE(session->fabric->advance_tick(10).ok());
  OF_REQUIRE_EQ(reserve(*session, other, 10).outcome, of::OutcomeCode::Applied);
  OF_REQUIRE(session->fabric->verify_invariants().all_hold);
}

OF_TEST(contract, an_activation_in_progress_keeps_its_claim) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "pending");
  const of::ConnectivityId id = reserved(*session, "pending", 10);
  const of::ActivationResult began = begin(*session, id);
  OF_REQUIRE_EQ(began.outcome, of::OutcomeCode::Applied);
  const of::ConnectivityId other = submit(*session, opposite(*session, "pending-opposite"));
  validate(*session, other);
  OF_REQUIRE(session->fabric->advance_tick(10).ok());
  OF_REQUIRE_EQ(reserve(*session, other, 10).refusal.code, of::RefusalCode::ConflictingClaim);
  OF_REQUIRE_EQ(session->fabric
                    ->commit_activation(of::CommitRequest{of::generate_attempt_id(), id, session->token,
                                                          began.activation_digest})
                    .state,
                of::ConnectivityState::Active);
}

OF_TEST(contract, an_expired_reservation_is_reported_until_activation) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "report");
  const of::ConnectivityId id = reserved(*session, "report", 10);
  OF_REQUIRE_EQ(expiry_reports(*session), 0u);
  OF_REQUIRE(session->fabric->advance_tick(10).ok());
  OF_REQUIRE_EQ(expiry_reports(*session), 1u);
  (void)id;
  const std::unique_ptr<Session> active = make_session(of::FabricOptions{}, "consumed");
  OF_REQUIRE_EQ(activate_path(*active->fabric, active->fixture, "consumed", active->token, 10).state,
                of::ConnectivityState::Active);
  OF_REQUIRE(active->fabric->advance_tick(10).ok());
  OF_REQUIRE_EQ(expiry_reports(*active), 0u);
}

OF_TEST(contract, a_failed_path_is_not_valid) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "failed");
  OF_REQUIRE_EQ(activate_path(*session->fabric, session->fixture, "failed", session->token).state,
                of::ConnectivityState::Active);
  const of::ConnectivityId id = only_object(*session);
  OF_REQUIRE_EQ(session->fabric->report_failed(health(*session, id)).state, of::ConnectivityState::Failed);
  const of::ValidationResult refused = session->fabric->validate(validation(*session, id));
  OF_REQUIRE_EQ(refused.outcome, of::OutcomeCode::Refused);
  OF_REQUIRE_EQ(refused.refusal.code, of::RefusalCode::IllegalTransition);
}

OF_TEST(contract, a_path_without_a_channel_claims_every_channel) {
  Session session;
  session.fabric = std::make_unique<of::OpticalFabric>(of::FabricOptions{});
  of::OpticalFabric& fabric = *session.fabric;
  const of::SiteId site = build_site(fabric, "any");
  of::OpticalNodeRegistration node;
  node.name = "any.node";
  node.site = site;
  const auto node_id = of::OpticalNodeId::from_value(fabric.register_optical_node(node).resource.id);
  const auto port = [&](const char* name) {
    of::PortRegistration registration;
    registration.name = name;
    registration.node = node_id;
    registration.sharing = of::SharingMode::Channelized;
    return of::PortId::from_value(fabric.register_port(registration).resource.id);
  };
  of::SpanRegistration span;
  span.name = "any.span";
  span.endpoint_a = port("any.a");
  span.endpoint_b = port("any.b");
  const of::ResourceRef span_ref = fabric.register_span(span).resource;
  of::ChannelRegistration channel;
  channel.name = "any.channel";
  const of::ResourceRef channel_ref = fabric.register_channel(channel).resource;
  session.source = attach_full_evidence(fabric, "any");
  session.token = acquire_site_authority(fabric, "controller-a", site);
  OF_REQUIRE(fabric
                 .refresh_from_source(session.source->describe().id,
                                      {of::as_ref(span.endpoint_a), of::as_ref(span.endpoint_b), span_ref,
                                       channel_ref},
                                      fixture_evidence_kinds(), 1000)
                 .ok());
  of::ConnectivityIntent intent;
  intent.name = "any.one-channel";
  intent.source_port = span.endpoint_a;
  intent.destination_port = span.endpoint_b;
  intent.channel = of::ChannelId::from_value(channel_ref.id);
  const of::ConnectivityId one = submit(session, intent);
  validate(session, one);
  OF_REQUIRE_EQ(reserve(session, one, 100).outcome, of::OutcomeCode::Applied);
  intent.name = "any.every-channel";
  intent.channel = of::ChannelId{};
  const of::ConnectivityId every = submit(session, intent);
  validate(session, every);
  OF_REQUIRE_EQ(reserve(session, every, 100).refusal.code, of::RefusalCode::ConflictingClaim);
}

OF_TEST(contract, a_requirement_asked_for_twice_is_one) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "twice");
  of::ConnectivityIntent intent = make_intent(session->fixture, "twice");
  intent.requirements.additional_required_kinds.assign(40, of::EvidenceKind::WavelengthAvailability);
  const of::ConnectivityId id = submit(*session, intent);
  OF_REQUIRE(session->fabric->advance_tick(1).ok());
  validate(*session, id);
}

OF_TEST(contract, a_request_that_is_too_large_refuses_only_itself) {
  const TempDirectory directory;
  of::FabricOptions options = stored(directory.file("fabric.store"));
  options.limits.max_record_payload_bytes = 64u * 1024u;
  const std::unique_ptr<Session> session = make_session(options, "large");
  OF_REQUIRE_EQ(activate_path(*session->fabric, session->fixture, "large", session->token).state,
                of::ConnectivityState::Active);
  const of::ConnectivityId id = only_object(*session);
  const of::HealthResult refused =
      session->fabric->report_degraded(health(*session, id, std::string(100000, 'x')));
  OF_REQUIRE_EQ(refused.outcome, of::OutcomeCode::Refused);
  OF_REQUIRE_EQ(refused.refusal.code, of::RefusalCode::CapacityExceeded);
  OF_REQUIRE_EQ(session->fabric->report_degraded(health(*session, id, "short")).state,
                of::ConnectivityState::Degraded);
}

OF_TEST(contract, a_span_is_registered_in_one_commit) {
  const TempDirectory directory;
  const std::filesystem::path path = directory.file("fabric.store");
  of::OpticalFabric fabric(stored(path));
  const LineFixture line = build_line(fabric, "span");
  const auto records = [&path]() { return of::inspect_persistence(path, of::Limits{}).value.records; };
  const std::size_t before = records();
  of::SpanRegistration span;
  span.name = "span.second";
  span.endpoint_a = line.port_a;
  span.endpoint_b = line.port_b;
  OF_REQUIRE_EQ(fabric.register_span(span).outcome, of::TopologyOutcome::Registered);
  OF_REQUIRE_EQ(records(), before + 1);
  const of::ResourceView port = fabric.describe_resource(of::as_ref(line.port_b)).value;
  OF_REQUIRE_EQ(port.related.back().id, of::derive_id<of::SpanId>("span.second").value());
}

OF_TEST(contract, a_closed_runtime_records_nothing) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "closed");
  const of::ConnectivityId id = submit(*session, make_intent(session->fixture, "closed"));
  const std::size_t before = session->fabric->accounting().attempt_records;
  OF_REQUIRE(session->fabric->close().ok());
  OF_REQUIRE_EQ(session->fabric->validate(validation(*session, id)).outcome, of::OutcomeCode::Refused);
  OF_REQUIRE_EQ(session->fabric->accounting().attempt_records, before);
}
