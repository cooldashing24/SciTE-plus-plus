#include <iostream>
#include <set>
#include <string>

#include "ILexer.h"
#include "Lexilla.h"

int main() {
  const int count = GetLexerCount();
  std::cout << "Linked Lexilla lexer count: " << count << "\n";
  if (count < 125) {
    std::cerr << "FAIL: expected all >= 125 Lexilla 5.6.0 lexers, got " << count
              << "\n";
    return 1;
  }

  std::set<std::string> names;
  int instantiated = 0;
  for (int i = 0; i < count; ++i) {
    char buf[256]{};
    GetLexerName(static_cast<unsigned int>(i), buf, sizeof(buf));
    names.emplace(buf);
    ILexer5 *lexer = CreateLexer(buf);
    if (!lexer) {
      std::cerr << "FAIL: CreateLexer returned null for lexer: " << buf << "\n";
      return 1;
    }
    lexer->Release();
    ++instantiated;
  }

  for (const char *req : {"cpp", "python", "rust", "hypertext", "css", "json",
                          "yaml", "markdown", "sql", "bash", "errorlist",
                          "null"}) {
    if (!names.contains(req)) {
      std::cerr << "FAIL: missing expected lexer: " << req << "\n";
      return 1;
    }
  }

  std::cout << "LEXILLA CHECK PASSED (" << count << " lexers linked, "
            << instantiated << " instantiated)\n";
  return 0;
}
