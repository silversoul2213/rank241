#pragma once

#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <istream>
#include <map>
#include <optional>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include "rank241/collection.hpp"

namespace rank241::cli {

using Json = nlohmann::json;
inline constexpr std::size_t max_line_bytes = 256 * 1024;

struct Failure : std::runtime_error {
    Failure(std::string_view error_code, std::string_view message, int exit_status = 2)
        : std::runtime_error(std::string(message)), code(error_code), exit(exit_status) {}
    std::string code;
    int exit;
    std::optional<std::size_t> line;
    std::optional<std::size_t> committed_prefix;
    std::optional<std::uint64_t> offset;
};

template <class T>
T unwrap(Result<T> result) {
    if (const auto* error = std::get_if<Status>(&result)) {
        throw Failure(error->code, error->message);
    }
    return std::get<T>(std::move(result));
}

class Arguments {
public:
    Arguments(int argc, char** argv);
    void allow(std::initializer_list<std::string_view> keys) const;
    [[nodiscard]] std::optional<std::string> optional(std::string_view key) const;
    [[nodiscard]] std::string require(std::string_view key) const;

private:
    std::map<std::string, std::string, std::less<>> values_;
};

class Lines {
public:
    explicit Lines(const std::string& path);
    [[nodiscard]] std::optional<Json> next();
    [[nodiscard]] std::size_t line() const { return line_; }

private:
    std::ifstream file_;
    std::istream* stream_;
    std::vector<char> buffer_;
    std::size_t line_ = 0;
};

[[nodiscard]] Json parse_object(std::string_view content);
[[nodiscard]] std::string read_text(const std::filesystem::path& path, std::size_t max_bytes);
[[nodiscard]] Json read_object(const std::filesystem::path& path,
                               std::size_t max_bytes = max_line_bytes);
void write_text(const std::filesystem::path& path, std::string_view content);
[[nodiscard]] const Json& required_field(const Json& object, std::string_view field);
[[nodiscard]] std::string as_string(const Json& value, std::string_view field);
[[nodiscard]] std::uint64_t as_unsigned(const Json& value, std::uint64_t maximum,
                                       std::string_view error_code, std::string_view message);
[[nodiscard]] std::uint64_t parse_unsigned(std::string_view value, std::uint64_t maximum,
                                          std::string_view field);
[[nodiscard]] Id parse_id(const Json& value);
[[nodiscard]] Settings parse_settings(const Arguments& arguments);
[[nodiscard]] Query parse_query(const Json& payload);
[[nodiscard]] Record parse_record(const Json& payload);
[[nodiscard]] Json query_json(const Query& query);
[[nodiscard]] Json hits_json(std::span<const Hit> hits);
[[nodiscard]] Json result_json(const Collection& collection, const Query& query,
                               const SearchResult& result);
[[nodiscard]] Json explain_result(const Collection& collection, const Query& query,
                                   const SearchResult& answer);
void load_rows(Collection& collection, const std::string& path);
void grid_pilot(const Collection& collection, const std::filesystem::path& out);
void graph_smoke(const Arguments& args);

} // namespace rank241::cli
