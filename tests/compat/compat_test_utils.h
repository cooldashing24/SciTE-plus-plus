#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unistd.h>
#include <vector>

namespace scite_compat {

namespace fs = std::filesystem;

struct ScopedTempDir {
  fs::path root;
  explicit ScopedTempDir(const std::string &prefix) {
    static std::atomic<uint64_t> counter{0};
    root = fs::temp_directory_path() /
           (prefix + "-" + std::to_string(static_cast<long>(::getpid())) +
            "-" +
            std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
  }
  ~ScopedTempDir() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
};

struct Probe {
  const char *role;
  const char *needle;
};

struct LanguageSpec {
  const char *id;
  const char *filename;
  const char *expected_lexer;
  const char *exc_tag; // "" or "EXC-NNN"
  bool requires_user_override;
  bool expect_fold_header;
  std::vector<Probe> probes;
};

inline const std::vector<LanguageSpec> &language_matrix() {
  static const std::vector<LanguageSpec> kMatrix = {
      {"c",
       "sample.c",
       "cpp",
       "",
       false,
       true,
       {{"comment_block", "/* block note */"},
        {"comment_line", "// line note"},
        {"keyword", "int "},
        {"string", "\"hello\""},
        {"number", "42"}}},
      {"cpp",
       "sample.cpp",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "int "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"python",
       "sample.py",
       "python",
       "",
       false,
       true,
       {{"comment", "# note"},
        {"keyword", "def "},
        {"number", "42"},
        {"string", "\"hi\""}}},
      {"javascript",
       "sample.js",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "function "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"typescript",
       "sample.ts",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "function "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"rust",
       "sample.rs",
       "rust",
       "EXC-004",
       true,
       true,
       {{"comment", "// note"},
        {"keyword", "fn "},
        {"number", "42"},
        {"string", "\"hi\""}}},
      {"go",
       "sample.go",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "func "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"java",
       "sample.java",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "public "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"csharp",
       "sample.cs",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "public "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"html",
       "sample.html",
       "hypertext",
       "",
       false,
       true,
       {{"comment", "<!-- note -->"},
        {"tag", "html"},
        {"attribute", "class"},
        {"string", "\"lead\""},
        {"number", "42"}}},
      {"css",
       "sample.css",
       "css",
       "",
       false,
       true,
       {{"comment", "/* note */"},
        {"tag", "body"},
        {"property", "content"},
        {"string", "\"hi\""},
        {"value", "42px"}}},
      {"json",
       "sample.json",
       "json",
       "",
       false,
       true,
       {{"property", "\"name\""},
        {"string", "\"scite\""},
        {"number", "42"},
        {"keyword", "true"}}},
      {"yaml",
       "sample.yaml",
       "yaml",
       "",
       false,
       true,
       {{"comment", "# note"},
        {"identifier", "service"},
        {"text", "\"scite\""},
        {"number", "42"},
        {"keyword", "true"}}},
      {"markdown",
       "sample.md",
       "markdown",
       "",
       false,
       false,
       {{"heading", "# Title"},
        {"strong", "**bold**"},
        {"code", "`code`"},
        {"ulist", "- item one"}}},
      {"sql",
       "sample.sql",
       "sql",
       "",
       false,
       true,
       {{"comment", "-- note"},
        {"keyword", "SELECT"},
        {"string", "'hi'"},
        {"number", "42"}}},
      {"bash",
       "sample.sh",
       "bash",
       "",
       false,
       true,
       {{"comment", "# note"},
        {"keyword", "if "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"plain",
       "sample.txt",
       "null",
       "",
       false,
       false,
       {{"text", "plain line one"},
        {"number_literal", "42"},
        {"string_literal", "\"hi\""}}},
  };
  return kMatrix;
}

} // namespace scite_compat
