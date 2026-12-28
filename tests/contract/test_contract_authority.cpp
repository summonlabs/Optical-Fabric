// Optical Fabric 1.0.0 - Summon Software Labs
// Contract of grants, leases, fences, and scopes.
#include "contract/contract.hpp"

namespace of = optical_fabric;
using namespace of_test;

OF_TEST(contract, a_late_duplicate_fences_nobody) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const of::AuthorityScope scope = of::AuthorityScope::of_site(build_site(fabric, "late"));
  const of::AuthorityRequest first = authority_request("controller-a", scope, 1000);
  const of::AuthorityResult granted = fabric.acquire_authority(first);
  const of::AuthorityResult again = fabric.acquire_authority(first);
  OF_REQUIRE_EQ(again.outcome, of::OutcomeCode::IdempotentReplay);
  OF_REQUIRE_EQ(again.token, granted.token);
  const of::AuthorityResult second =
      fabric.acquire_authority(authority_request("controller-b", scope, 1000));
  OF_REQUIRE_EQ(fabric.acquire_authority(first).outcome, of::OutcomeCode::IdempotentReplay);
  OF_REQUIRE(fabric.check_authority(second.token).current());
}

OF_TEST(contract, an_attempt_belongs_to_one_operation) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "attempt");
  const of::ConnectivityId id = submit(*session, make_intent(session->fixture, "attempt"));
  const of::ValidateRequest request = validation(*session, id);
  OF_REQUIRE_EQ(session->fabric->validate(request).outcome, of::OutcomeCode::Applied);
  of::AuthorityRequest reused = authority_request("controller-b", session->token.scope, 1000);
  reused.attempt = request.attempt;
  OF_REQUIRE_EQ(session->fabric->acquire_authority(reused).refusal.code,
                of::RefusalCode::AttemptConflict);
  OF_REQUIRE_EQ(session->fabric->renew_authority(reused).refusal.code, of::RefusalCode::AttemptConflict);
  OF_REQUIRE(session->fabric->check_authority(session->token).current());
  OF_REQUIRE_EQ(session->fabric->validate(request).outcome, of::OutcomeCode::IdempotentReplay);
}

OF_TEST(contract, a_lease_that_ran_out_is_not_renewed) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const of::AuthorityScope scope = of::AuthorityScope::of_site(build_site(fabric, "expired"));
  OF_REQUIRE(fabric.acquire_authority(authority_request("controller-a", scope, 10)).outcome ==
             of::OutcomeCode::Applied);
  OF_REQUIRE(fabric.advance_tick(10).ok());
  const of::AuthorityResult refused =
      fabric.renew_authority(authority_request("controller-a", scope, 10));
  OF_REQUIRE_EQ(refused.outcome, of::OutcomeCode::Refused);
  OF_REQUIRE_EQ(refused.refusal.code, of::RefusalCode::NotAuthoritative);
}

OF_TEST(contract, a_lease_ends_before_the_clock_does) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const of::AuthorityScope scope = of::AuthorityScope::of_site(build_site(fabric, "end"));
  OF_REQUIRE(fabric.advance_tick(kLast - 20).ok());
  OF_REQUIRE_EQ(fabric.acquire_authority(authority_request("controller-a", scope, 100)).refusal.code,
                of::RefusalCode::InvalidArgument);
  OF_REQUIRE(fabric.acquire_authority(authority_request("controller-a", scope, 10)).outcome ==
             of::OutcomeCode::Applied);
}

OF_TEST(contract, a_fence_keeps_its_reason) {
  of::OpticalFabric fabric{of::FabricOptions{}};
  const of::SiteId site = build_site(fabric, "reason");
  const of::AuthorityToken token = acquire_site_authority(fabric, "controller-a", site);
  of::FenceRequest fence;
  fence.attempt = of::generate_attempt_id();
  fence.holder = controller("operator");
  fence.scope = token.scope;
  fence.reason = of::FenceReason::ScopeRevoked;
  OF_REQUIRE_EQ(fabric.fence(fence).fenced.reason, of::FenceReason::ScopeRevoked);
  const std::string detail = fabric.check_authority(token).detail;
  OF_REQUIRE_MSG(detail.find("scope_revoked") != std::string::npos, detail);
}

OF_TEST(contract, a_path_through_two_sites_needs_authority_over_both) {
  const std::unique_ptr<Session> session = make_session(of::FabricOptions{}, "near");
  of::OpticalFabric& fabric = *session->fabric;
  of::OpticalNodeRegistration node;
  node.name = "far.node";
  node.site = build_site(fabric, "far");
  of::PortRegistration port;
  port.name = "far.port";
  port.node = of::OpticalNodeId::from_value(fabric.register_optical_node(node).resource.id);
  of::SpanRegistration span;
  span.name = "far.span";
  span.endpoint_a = session->fixture.port_b_far;
  span.endpoint_b = of::PortId::from_value(fabric.register_port(port).resource.id);
  OF_REQUIRE_EQ(fabric.register_span(span).outcome, of::TopologyOutcome::Registered);
  of::ConnectivityIntent intent = make_intent(session->fixture, "two-sites");
  intent.destination_port = span.endpoint_b;
  const of::ConnectivityId id = submit(*session, intent);
  OF_REQUIRE_EQ(fabric.validate(validation(*session, id)).refusal.code,
                of::RefusalCode::NotAuthoritative);
  session->token =
      fabric.acquire_authority(authority_request("controller-a", of::AuthorityScope::global(), 1000))
          .token;
  OF_REQUIRE_NE(fabric.validate(validation(*session, id)).refusal.code,
                of::RefusalCode::NotAuthoritative);
}
