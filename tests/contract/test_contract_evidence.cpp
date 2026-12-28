// Optical Fabric 1.0.0 - Summon Software Labs
// Contract of observations, producers, and what a request may ask for.
#include "contract/contract.hpp"

namespace of = optical_fabric;
using namespace of_test;

namespace {

constexpr of::EvidenceKind kCapability = of::EvidenceKind::PortCapability;

[[nodiscard]] of::SourceId source_named(const std::string& name) {
  return of::derive_named_id<of::SourceId>("source", name);
}

[[nodiscard]] of::EvidenceState state_of(const of::OpticalFabric& fabric, of::ResourceRef subject,
                                         of::EvidenceKind kind) {
  of::EvidenceRequirement requirement;
  requirement.subject = subject;
  requirement.kind = kind;
  return fabric.evaluate_requirement(requirement).state;
}

/// A producer that looks at the runtime while it describes itself.
class CuriousSource final : public of::IEvidenceSource {
 public:
  explicit CuriousSource(const of::OpticalFabric& fabric) : fabric_(fabric) {}
  [[nodiscard]] of::SourceDescriptor describe() const override {
    of::SourceDescriptor descriptor;
    descriptor.id = source_named("curious");
    descriptor.runtime = "curious";
    descriptor.instance = fabric_.current_tick().to_string();
    descriptor.produced = {kCapability};
    return descriptor;
  }
  [[nodiscard]] of::Result<of::EvidenceBundle> poll(const of::EvidencePollRequest&) override {
    return of::Result<of::EvidenceBundle>::success(of::EvidenceBundle{});
  }

 private:
  const of::OpticalFabric& fabric_;
};

}  // namespace

OF_TEST(contract, a_number_that_does_not_fit_is_refused) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const of::Tick before = fabric.current_tick();
  OF_REQUIRE_EQ(ask(fabric, "advance_tick", {{"delta", "30000000000000000000"}}).get("status"),
                std::string("refused"));
  OF_REQUIRE_EQ(fabric.current_tick(), before);
}

OF_TEST(contract, a_channel_index_is_never_cut) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  OF_REQUIRE_EQ(ask(fabric, "register_channel", {{"name", "ch"}, {"index", "4294967296"}}).get("status"),
                std::string("refused"));
  OF_REQUIRE_EQ(ask(fabric, "register_channel", {{"name", "ch"}, {"index", "4294967295"}}).get("status"),
                std::string("ok"));
}

OF_TEST(contract, the_clock_never_passes_its_end) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const of::Tick before = fabric.current_tick();
  OF_REQUIRE(!fabric.advance_tick(kLast).ok());
  OF_REQUIRE_EQ(fabric.current_tick(), before);
  OF_REQUIRE(fabric.advance_tick(1).ok());
}

OF_TEST(contract, a_sequence_stands_for_one_statement) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const LineFixture line = build_line(fabric, "seq");
  const of::EvidenceRecord known =
      make_record(of::as_ref(line.port_a), kCapability, of::EvidenceState::Known, "unit",
                  source_named("unit"), 1, fabric.current_tick(), 100);
  OF_REQUIRE(fabric.ingest_evidence(known).ok());
  OF_REQUIRE(fabric.ingest_evidence(known).ok());
  of::EvidenceRecord changed = known;  // the digest still claims the old content
  changed.state = of::EvidenceState::Invalid;
  const of::Result<of::EvidenceId> refused = fabric.ingest_evidence(changed);
  OF_REQUIRE(!refused.ok());
  OF_REQUIRE_EQ(refused.status.code, of::ErrorCode::ConflictingEvidence);
}

OF_TEST(contract, a_producer_is_asked_without_the_lock) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  fabric.register_evidence_source(std::make_shared<CuriousSource>(fabric));
  const LineFixture line = build_line(fabric, "curious");
  OF_REQUIRE_EQ(state_of(fabric, of::as_ref(line.port_a), kCapability), of::EvidenceState::Unknown);
}

OF_TEST(contract, an_observation_names_its_producer) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const LineFixture line = build_line(fabric, "nil");
  OF_REQUIRE(!fabric
                  .ingest_evidence(make_record(of::as_ref(line.port_a), kCapability,
                                               of::EvidenceState::Known, "unit", of::SourceId{}, 1,
                                               fabric.current_tick(), 100))
                  .ok());
}

OF_TEST(contract, an_advisory_observation_never_blocks) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const LineFixture line = build_line(fabric, "advisory");
  const of::ResourceRef port = of::as_ref(line.port_a);
  OF_REQUIRE(fabric
                 .ingest_evidence(make_record(port, kCapability, of::EvidenceState::Known, "unit",
                                              source_named("binding"), 1, fabric.current_tick(), 100))
                 .ok());
  of::EvidenceRecord hint = make_record(port, kCapability, of::EvidenceState::Incomplete, "unit",
                                        source_named("advisory"), 1, fabric.current_tick(), 100);
  hint.advisory = true;
  OF_REQUIRE(fabric.ingest_evidence(hint).ok());
  OF_REQUIRE_EQ(state_of(fabric, port, kCapability), of::EvidenceState::Known);
}

OF_TEST(contract, producers_that_agree_do_not_conflict) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const LineFixture line = build_line(fabric, "agree");
  const auto observe = [&](const std::string& producer, const std::string& sequence) {
    return ask(fabric, "ingest_observation",
               {{"subject", of::as_ref(line.port_a).to_string()},
                {"kind", "port-capability"},
                {"runtime", producer},
                {"source", source_named(producer).to_string()},
                {"sequence", sequence},
                {"validity", "100"}})
        .get("status");
  };
  OF_REQUIRE_EQ(observe("first", "1"), std::string("ok"));
  OF_REQUIRE_EQ(observe("second", "7"), std::string("ok"));
  OF_REQUIRE_EQ(state_of(fabric, of::as_ref(line.port_a), kCapability), of::EvidenceState::Known);
}

OF_TEST(contract, a_full_registry_still_takes_a_newer_description) {
  of::FabricOptions options;
  options.limits.max_evidence_sources = 1;
  of::OpticalFabric fabric(options);
  const LineFixture line = build_line(fabric, "replace");
  fabric.register_evidence_source(
      std::make_shared<SyntheticSource>("model", "one", std::vector<of::EvidenceKind>{}));
  OF_REQUIRE_EQ(state_of(fabric, of::as_ref(line.port_a), kCapability), of::EvidenceState::Unsupported);
  fabric.register_evidence_source(
      std::make_shared<SyntheticSource>("model", "one", std::vector<of::EvidenceKind>{kCapability}));
  OF_REQUIRE_EQ(state_of(fabric, of::as_ref(line.port_a), kCapability), of::EvidenceState::Unknown);
}

OF_TEST(contract, a_silent_producer_is_missing_evidence) {
  Session session;
  session.fabric = std::make_unique<of::OpticalFabric>(of::FabricOptions{});
  session.fixture = build_line(*session.fabric, "silent");
  session.source = attach_full_evidence(*session.fabric, "silent");
  session.token = acquire_site_authority(*session.fabric, "controller-a", session.fixture.site);
  const of::ConnectivityId id = submit(session, make_intent(session.fixture, "silent"));
  OF_REQUIRE_EQ(session.fabric->validate(validation(session, id)).refusal.code,
                of::RefusalCode::MissingEvidence);
}

OF_TEST(contract, telemetry_nobody_produces_is_refused_at_submission) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "telemetry");
  of::ConnectivityIntent intent = make_intent(session->fixture, "telemetry");
  intent.requirements.additional_required_kinds = {of::EvidenceKind::OpticalPowerTelemetry};
  intent.requirements.allow_unsupported_advisory = false;
  const of::IntentSubmission refused = session->fabric->submit_intent(intent);
  OF_REQUIRE_EQ(refused.outcome, of::IntentOutcome::Refused);
  OF_REQUIRE_EQ(refused.refusal.code, of::RefusalCode::UnsupportedEvidenceKind);
  intent.requirements.allow_unsupported_advisory = true;
  OF_REQUIRE_EQ(session->fabric->submit_intent(intent).outcome, of::IntentOutcome::Accepted);
}

OF_TEST(contract, a_route_brings_its_channel) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "planner");
  const LineFixture& line = session->fixture;
  of::PortRegistration port;
  port.name = "planner.island";
  port.node = line.node_b;
  const of::PortId island =
      of::PortId::from_value(session->fabric->register_port(port).resource.id);
  const auto planner = std::make_shared<ScriptedPlanner>("scripted");
  planner->set_route({of::as_ref(line.port_a_far), of::as_ref(line.cross_a), of::as_ref(line.port_a),
                      of::as_ref(line.span), of::as_ref(line.port_b), of::as_ref(island)},
                     line.channel);
  session->fabric->attach_planner(planner);
  of::ConnectivityIntent intent = make_intent(line, "planned");
  intent.destination_port = island;
  intent.channel = of::ChannelId{};
  const of::ConnectivityId id = submit(*session, intent);
  OF_REQUIRE_EQ(session->fabric->describe_connectivity(id).value.channel, line.channel);
  intent.name = "planned-other";
  intent.channel = line.channel_alt;
  OF_REQUIRE_EQ(session->fabric->submit_intent(intent).outcome, of::IntentOutcome::Refused);
}

OF_TEST(contract, a_word_is_no_switch) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "switch");
  const auto submit_with = [&](const std::string& value) {
    return ask(*session->fabric, "submit_intent",
               {{"name", "switch"},
                {"source", session->fixture.port_a_far.to_string()},
                {"destination", session->fixture.port_b_far.to_string()},
                {"require_operational", value}})
        .get("status");
  };
  OF_REQUIRE_EQ(submit_with("yes"), std::string("refused"));
  OF_REQUIRE_EQ(submit_with("1"), std::string("ok"));
}

OF_TEST(contract, every_documented_query_is_answered) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "queries");
  OF_REQUIRE_EQ(activate_path(*session->fabric, session->fixture, "queries", session->token).state,
                of::ConnectivityState::Active);
  OF_REQUIRE_EQ(ask(*session->fabric, "topology").get("resources"), std::string("12"));
  OF_REQUIRE_EQ(ask(*session->fabric, "claims").get("claims"), std::string("7"));
  OF_REQUIRE_EQ(ask(*session->fabric, "diagnose").get("status"), std::string("ok"));
}
