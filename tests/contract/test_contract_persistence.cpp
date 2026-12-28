// Optical Fabric 1.0.0 - Summon Software Labs
// Contract of what a restart finds.
#include "contract/contract.hpp"

namespace of = optical_fabric;
using namespace of_test;

namespace {

/// A compaction cannot create its temporary file while this exists.
class CompactionBlock {
 public:
  explicit CompactionBlock(const std::filesystem::path& store) : path_(store) {
    path_ += ".compact";
    std::filesystem::create_directories(path_ / "held");
  }
  CompactionBlock(const CompactionBlock&) = delete;
  CompactionBlock& operator=(const CompactionBlock&) = delete;
  ~CompactionBlock() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }

 private:
  std::filesystem::path path_;
};

/// The offset of a field in the frame of the second record of a store.
[[nodiscard]] std::size_t in_second_record(const std::string& bytes, std::size_t field) {
  std::size_t length = 0;
  for (std::size_t index = 4; index-- > 0;) {
    length = length * 256 + static_cast<unsigned char>(bytes.at(24 + 8 + index));
  }
  return 24 + 16 + length + field;
}

/// Damages the second record of a store with three records behind the first.
void refuses_damage_at(std::size_t field, char change) {
  const TempDirectory directory;
  const std::filesystem::path path = directory.file("fabric.store");
  {
    of::OpticalFabric fabric(stored(path));
    OF_REQUIRE(fabric.advance_tick(1).ok());
    OF_REQUIRE(fabric.advance_tick(1).ok());
    OF_REQUIRE(fabric.advance_tick(1).ok());
  }
  std::string damaged = bytes_of(path);
  char& target = damaged.at(in_second_record(damaged, field));
  target = static_cast<char>(target ^ change);
  write_bytes(path, damaged);
  const of::Result<of::PersistenceInspection> inspection = of::inspect_persistence(path, of::Limits{});
  OF_REQUIRE(inspection.ok());
  OF_REQUIRE(!inspection.value.tail_torn);
  OF_REQUIRE(inspection.value.trailing_bytes > 0);
  of::OpticalFabric fabric(stored(path));
  OF_REQUIRE(fabric.closed());
  OF_REQUIRE_EQ(fabric.recovery().status, of::RecoveryStatus::Rejected);
  OF_REQUIRE(bytes_of(path) == damaged);
}

}  // namespace

OF_TEST(contract, a_full_history_does_not_close_the_store) {
  const TempDirectory directory;
  of::FabricOptions options = stored(directory.file("fabric.store"));
  options.limits.max_attempt_history_per_object = 4;
  of::ConnectivityId id{};
  {
    const std::unique_ptr<Session> session = make_session(options, "full");
    id = reserved(*session, "full", 100);
    OF_REQUIRE_EQ(begin(*session, id).outcome, of::OutcomeCode::Applied);
  }
  for (int restart = 0; restart < 2; ++restart) {
    const of::OpticalFabric fabric(options);
    OF_REQUIRE_MSG(!fabric.closed(), fabric.recovery().detail);
    OF_REQUIRE_EQ(fabric.describe_connectivity(id).value.state, of::ConnectivityState::Failed);
  }
}

OF_TEST(contract, a_state_larger_than_one_record_survives_a_restart) {
  const TempDirectory directory;
  of::FabricOptions options = stored(directory.file("fabric.store"));
  options.limits.max_record_payload_bytes = 32u * 1024u;
  of::Digest128 topology{};
  {
    of::OpticalFabric fabric(options);
    for (int index = 0; index < 200; ++index) {
      of::SiteRegistration site;
      site.name = "site-" + std::to_string(index);
      OF_REQUIRE_EQ(fabric.register_site(site).outcome, of::TopologyOutcome::Registered);
    }
    topology = fabric.topology().digest;
  }
  for (int restart = 0; restart < 2; ++restart) {
    of::OpticalFabric fabric(options);
    OF_REQUIRE_MSG(!fabric.closed(), fabric.recovery().detail);
    OF_REQUIRE_EQ(fabric.topology().digest, topology);
    OF_REQUIRE(fabric.advance_tick(1).ok());
  }
  const of::Result<of::PersistenceInspection> inspection =
      of::inspect_persistence(options.store_path, options.limits);
  OF_REQUIRE(inspection.ok());
  OF_REQUIRE_EQ(inspection.value.checkpoints, 1u);
}

OF_TEST(contract, a_failed_compaction_does_not_refuse_the_commit) {
  const TempDirectory directory;
  of::FabricOptions options = stored(directory.file("fabric.store"));
  options.limits.max_journal_bytes = 1;
  of::Tick last{};
  {
    of::OpticalFabric fabric(options);
    {
      const CompactionBlock block(options.store_path);
      OF_REQUIRE(fabric.advance_tick(1).ok());
      OF_REQUIRE(fabric.advance_tick(1).ok());
    }
    OF_REQUIRE(fabric.advance_tick(1).ok());
    last = fabric.current_tick();
  }
  const of::OpticalFabric fabric(options);
  OF_REQUIRE_EQ(fabric.current_tick(), last);
}

OF_TEST(contract, a_refused_open_frees_the_store) {
  const TempDirectory directory;
  const of::FabricOptions options = stored(directory.file("fabric.store"));
  auto block = std::make_unique<CompactionBlock>(options.store_path);
  const of::OpticalFabric refused(options);
  OF_REQUIRE(refused.closed());
  OF_REQUIRE_EQ(refused.recovery().status, of::RecoveryStatus::Rejected);
  block.reset();
  const of::OpticalFabric next(options);
  OF_REQUIRE_MSG(!next.closed(), next.recovery().detail);
}

OF_TEST(contract, a_damaged_length_cuts_no_later_commit) { refuses_damage_at(10, 0x10); }

OF_TEST(contract, a_damaged_magic_cuts_no_later_commit) { refuses_damage_at(0, 0x01); }

OF_TEST(contract, the_oldest_attempt_is_forgotten_first_after_a_restart) {
  const TempDirectory directory;
  of::FabricOptions options = stored(directory.file("fabric.store"));
  options.limits.max_attempt_history_per_object = 4;
  options.limits.max_attempt_history_total = 4;
  const auto attempt = [](of::OpticalFabric& fabric, std::uint64_t id, const char* object) {
    of::ValidateRequest request;
    request.attempt = of::AttemptId::from_value(id);
    request.connectivity = of::derive_named_id<of::ConnectivityId>("connectivity", object);
    return fabric.validate(request).refusal.code;
  };
  {
    of::OpticalFabric fabric(options);
    for (const std::uint64_t id : {9u, 8u, 7u, 6u}) {
      OF_REQUIRE_EQ(attempt(fabric, id, "absent"), of::RefusalCode::UnknownResource);
    }
  }
  // The first restart reads the journal, the second one the checkpoint.
  OF_REQUIRE(!of::OpticalFabric(options).closed());
  of::OpticalFabric fabric(options);
  OF_REQUIRE_EQ(attempt(fabric, 5, "absent"), of::RefusalCode::UnknownResource);
  OF_REQUIRE_EQ(attempt(fabric, 6, "other"), of::RefusalCode::AttemptConflict);
}

OF_TEST(contract, a_store_path_may_have_any_name) {
  const TempDirectory directory;
  const std::filesystem::path path =
      directory.path() / std::filesystem::path(u8"\u5149-\u0444\u0430\u0439\u043b.store");
  const of::OpticalFabric fabric(stored(path));
  OF_REQUIRE(!fabric.closed());
  const of::Result<of::PersistenceInspection> inspection = of::inspect_persistence(path, of::Limits{});
  OF_REQUIRE(inspection.ok());
  OF_REQUIRE(inspection.value.locked_by_writer);
}

OF_TEST(contract, a_missing_directory_is_no_other_writer) {
  const TempDirectory directory;
  const of::OpticalFabric fabric(stored(directory.path() / "missing" / "fabric.store"));
  OF_REQUIRE(fabric.closed());
  const std::string detail = fabric.recovery().detail;
  OF_REQUIRE_MSG(detail.find("another process") == std::string::npos, detail);
}
