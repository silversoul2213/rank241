#pragma once

#include "session.hpp"

namespace rank241::cli {

[[nodiscard]] std::vector<Id> hit_ids(std::span<const Hit> hits);
[[nodiscard]] Json replay_command(const Session& session, const Query& query, bool private_path = false);
[[nodiscard]] Json explain_command(Session& session, const Query& query, const Arguments& args);
[[nodiscard]] Json check_command(Session& session, const std::filesystem::path& directory);
[[nodiscard]] Json audit_command(Session& session, const Arguments& args);

} // namespace rank241::cli
