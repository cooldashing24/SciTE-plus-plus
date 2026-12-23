// Compatibility Suite test for bundled Lua 5.3.4 (LuaExtension) wiring,
// globals, lifecycle hooks, auto-reload, error handling, and host isolation.
// Tests strictly through the public C ABI (editor_api.h).

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "SciTE.h"
#include "Scintilla.h"
#include "editor_api.h"

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check_impl(bool cond, const char *expr, int line,
                const std::string &detail = {}) {
  if (!cond) {
    std::cerr << "FAIL line " << line << ": " << expr;
    if (!detail.empty()) {
      std::cerr << " (" << detail << ")";
    }
    std::cerr << "\n";
    ++g_failures;
  }
}

#define CHECK(expr) check_impl((expr), #expr, __LINE__)
#define CHECK_MSG(expr, msg) check_impl((expr), #expr, __LINE__, (msg))

struct CapturedEvents {
  std::vector<std::pair<SciteStatus, std::string>> errors;
  bool saw_output_visible = false;

  static void cb(const SciteEvent *ev, void *ctx) {
    auto *self = static_cast<CapturedEvents *>(ctx);
    if (!ev || !self) {
      return;
    }
    if (ev->kind == SCITE_EV_ERROR) {
      self->errors.emplace_back(
          ev->data.error.code,
          ev->data.error.message ? ev->data.error.message : "");
    } else if (ev->kind == SCITE_EV_CHROME_VISIBILITY &&
               ev->data.chrome_visibility.show_output) {
      self->saw_output_visible = true;
    }
  }
};

void write_file(const fs::path &p, const std::string &content) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << content;
}

std::string get_pane_text(SciteHost *host, ScitePane pane) {
  intptr_t len = 0;
  if (scite_host_send_message(host, pane, SCI_GETLENGTH, 0, 0, &len) !=
          SCITE_OK ||
      len <= 0) {
    return {};
  }
  std::string buf(static_cast<size_t>(len) + 1, '\0');
  scite_host_send_message(host, pane, SCI_GETTEXT,
                          static_cast<uintptr_t>(buf.size()),
                          reinterpret_cast<intptr_t>(buf.data()), nullptr);
  buf.resize(static_cast<size_t>(len));
  return buf;
}

void set_pane_text(SciteHost *host, ScitePane pane, const std::string &text) {
  scite_host_send_message(host, pane, SCI_SETTEXT, 0,
                          reinterpret_cast<intptr_t>(text.c_str()), nullptr);
}

void clear_output(SciteHost *host) {
  scite_host_send_message(host, SCITE_PANE_OUTPUT, SCI_CLEARALL, 0, 0, nullptr);
}

std::string get_prop(SciteHost *host, const char *key) {
  size_t needed = 0;
  if (scite_host_get_property(host, key, nullptr, 0, &needed) != SCITE_OK ||
      needed == 0) {
    return {};
  }
  std::string buf(needed, '\0');
  if (scite_host_get_property(host, key, buf.data(), buf.size(), &needed) !=
      SCITE_OK) {
    return {};
  }
  if (!buf.empty() && buf.back() == '\0') {
    buf.pop_back();
  }
  return buf;
}

SciteHostConfig make_cfg(const char *default_home, const fs::path &user_home,
                         CapturedEvents *events) {
  SciteHostConfig cfg{};
  cfg.abi_version = SCITE_HOST_ABI_VERSION;
  cfg.struct_size = sizeof(SciteHostConfig);
  cfg.default_home_utf8 = default_home;
  cfg.user_home_utf8 = user_home.c_str();
  cfg.on_event = &CapturedEvents::cb;
  cfg.user_data = events;
  return cfg;
}

bool contains(const std::string &haystack, const std::string &needle) {
  return haystack.find(needle) != std::string::npos;
}

void test_startup_globals_and_hooks(const char *scite_props_dir,
                                    const fs::path &root) {
  const fs::path tmp = root / "startup_globals_hooks";
  const fs::path user_home = tmp / "user";
  const fs::path startup_lua = user_home / "startup.lua";
  const fs::path file_a = tmp / "alpha.txt";
  const fs::path file_b = tmp / "beta.txt";

  write_file(file_a, "hello alpha world\n");
  write_file(file_b, "hello beta world\n");

  write_file(
      startup_lua,
      R"lua(
print("STARTUP_OK:" .. _VERSION)
props["lua.startup.ran"] = "yes"
props["lua.temp.key"] = "tempval"
props["lua.temp.key"] = nil

function OnOpen(fn)
  trace("HOOK:OnOpen:" .. fn .. "\n")
end

function OnSwitchFile(fn)
  trace("HOOK:OnSwitchFile:" .. fn .. "\n")
end

function OnBeforeSave(fn)
  trace("HOOK:OnBeforeSave:" .. fn .. "\n")
  return false
end

function OnSave(fn)
  trace("HOOK:OnSave:" .. fn .. "\n")
end

function OnClose(fn)
  trace("HOOK:OnClose:" .. fn .. "\n")
end

function LuaMutate(arg)
  props["lua.cmd.arg"] = arg
  local orig = editor:textrange(0, editor.Length)
  editor:append("LUA_APPEND:" .. arg .. "\n")
  local pos, endpos = editor:findtext("LUA_APPEND")
  local cname = scite.ConstantName(SCI_GETLENGTH)
  local sent_len = scite.SendEditor(SCI_GETLENGTH)
  output:append("CMD_OUT:" .. arg .. ":" .. tostring(pos) .. ":" .. tostring(endpos) .. ":" .. cname .. ":" .. tostring(sent_len) .. ":ORIG_LEN=" .. tostring(#orig) .. "\n")
end

function LuaImmediate(arg)
  trace("IMMED:" .. arg .. "\n")
end

function LuaMatchReplace()
  local count = 0
  for m in editor:match("alpha") do
    m:replace("OMEGA")
    count = count + 1
  end
  trace("MATCH_COUNT:" .. tostring(count) .. "\n")
end

function LuaReloadProps()
  scite.ReloadProperties()
  trace("RELOADED_VIA_SCITE\n")
end
)lua");

  write_file(user_home / "SciTEUser.properties",
             "ext.lua.startup.script=" + startup_lua.string() + "\n" +
                 "command.name.0.*=Lua Mutate\n"
                 "command.0.*=LuaMutate arg42\n"
                 "command.subsystem.0.*=3\n"
                 "command.mode.0.*=savebefore:no\n"
                 "command.name.1.*=Lua Immediate\n"
                 "command.1.*=LuaImmediate fast\n"
                 "command.subsystem.1.*=7\n"
                 "command.mode.1.*=savebefore:no\n"
                 "command.name.2.*=Lua Match\n"
                 "command.2.*=LuaMatchReplace\n"
                 "command.subsystem.2.*=3\n"
                 "command.mode.2.*=savebefore:no\n"
                 "command.name.3.*=Lua Reload\n"
                 "command.3.*=LuaReloadProps\n"
                 "command.subsystem.3.*=3\n"
                 "command.mode.3.*=savebefore:no\n");

  CapturedEvents events;
  SciteHostConfig cfg = make_cfg(scite_props_dir, user_home, &events);
  SciteHost *host = nullptr;
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
  CHECK(host != nullptr);

  // Verify startup script ran (bundled Lua 5.3.x) and mutated props.
  const std::string startup_out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(startup_out, "STARTUP_OK:Lua 5.3"), startup_out);
  CHECK(events.saw_output_visible);
  CHECK_MSG(get_prop(host, "lua.startup.ran") == "yes",
            get_prop(host, "lua.startup.ran"));
  CHECK_MSG(get_prop(host, "lua.temp.key").empty(),
            get_prop(host, "lua.temp.key"));

  // Open file_a into empty buffer 0 -> OnOpen fires (no buffer switch yet)
  clear_output(host);
  CHECK(scite_host_open_path(host, file_a.c_str()) == SCITE_OK);
  std::string out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "HOOK:OnOpen:" + file_a.string()), out);

  // Run subsystem=3 (extension) Lua command -> editor, output, props, scite globals
  clear_output(host);
  CHECK(scite_host_run_tool_index(host, 0) == SCITE_OK);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "CMD_OUT:arg42:"), out);
  CHECK_MSG(contains(out, "SCI_GETLENGTH"), out);
  CHECK_MSG(get_prop(host, "lua.cmd.arg") == "arg42",
            get_prop(host, "lua.cmd.arg"));
  const std::string editor_after_append = get_pane_text(host, SCITE_PANE_EDITOR);
  CHECK_MSG(contains(editor_after_append, "LUA_APPEND:arg42\n"),
            editor_after_append);

  // Run subsystem=7 (immediate) Lua command
  clear_output(host);
  CHECK(scite_host_run_tool_index(host, 1) == SCITE_OK);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "IMMED:fast"), out);

  // editor:match / m:replace
  clear_output(host);
  CHECK(scite_host_run_tool_index(host, 2) == SCITE_OK);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "MATCH_COUNT:1"), out);
  CHECK_MSG(contains(get_pane_text(host, SCITE_PANE_EDITOR), "hello OMEGA world"),
            get_pane_text(host, SCITE_PANE_EDITOR));

  // Save -> OnBeforeSave + OnSave (in order)
  clear_output(host);
  CHECK(scite_host_save(host) == SCITE_OK);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  const size_t before_pos = out.find("HOOK:OnBeforeSave:" + file_a.string());
  const size_t save_pos = out.find("HOOK:OnSave:" + file_a.string());
  CHECK_MSG(before_pos != std::string::npos, out);
  CHECK_MSG(save_pos != std::string::npos, out);
  CHECK(before_pos < save_pos);

  // Open file_b (in second buffer), switch back to file_a -> OnSwitchFile
  clear_output(host);
  CHECK(scite_host_open_path(host, file_b.c_str()) == SCITE_OK);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "HOOK:OnOpen:" + file_b.string()), out);
  clear_output(host);
  CHECK(scite_host_activate_buffer(host, 0) == SCITE_OK);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "HOOK:OnSwitchFile:" + file_a.string()), out);

  // Close buffer 0 -> OnClose
  clear_output(host);
  CHECK(scite_host_close_buffer(host, 0) == SCITE_OK);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "HOOK:OnClose:" + file_a.string()), out);

  // scite.ReloadProperties()
  clear_output(host);
  CHECK(scite_host_run_tool_index(host, 3) == SCITE_OK);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "RELOADED_VIA_SCITE"), out);

  // No spurious error events during valid execution
  CHECK_MSG(events.errors.empty(),
            events.errors.empty() ? "" : events.errors.front().second);

  scite_host_destroy(host);
}

void test_auto_reload_and_reset(const char *scite_props_dir,
                                const fs::path &root) {
  const fs::path tmp = root / "auto_reload";
  const fs::path user_home = tmp / "user";
  const fs::path startup_lua = user_home / "startup.lua";

  write_file(startup_lua, "print('VERSION_ONE')\n");
  write_file(user_home / "SciTEUser.properties",
             "ext.lua.startup.script=" + startup_lua.string() + "\n" +
                 "ext.lua.auto.reload=1\n"
                 "ext.lua.reset=1\n");

  CapturedEvents events;
  SciteHostConfig cfg = make_cfg(scite_props_dir, user_home, &events);
  SciteHost *host = nullptr;
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
  CHECK_MSG(contains(get_pane_text(host, SCITE_PANE_OUTPUT), "VERSION_ONE"),
            get_pane_text(host, SCITE_PANE_OUTPUT));

  // Open startup.lua in editor, modify it, save -> ext.lua.auto.reload=1 reloads it
  CHECK(scite_host_open_path(host, startup_lua.c_str()) == SCITE_OK);
  clear_output(host);
  set_pane_text(host, SCITE_PANE_EDITOR, "print('VERSION_TWO')\n");
  CHECK(scite_host_save(host) == SCITE_OK);
  std::string out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "VERSION_TWO"), out);

  // Modify file on disk and call reload_properties -> ext.lua.reset=1 reloads it
  write_file(startup_lua, "print('VERSION_THREE')\n");
  clear_output(host);
  CHECK(scite_host_reload_properties(host) == SCITE_OK);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "VERSION_THREE"), out);

  scite_host_destroy(host);
}

void test_error_handling_without_crash(const char *scite_props_dir,
                                       const fs::path &root) {
  // 1. Syntax error in startup script
  {
    const fs::path tmp = root / "err_syntax";
    const fs::path user_home = tmp / "user";
    const fs::path startup_lua = user_home / "bad_syntax.lua";
    write_file(startup_lua, "function broken( end\n");
    write_file(user_home / "SciTEUser.properties",
               "ext.lua.startup.script=" + startup_lua.string() + "\n");

    CapturedEvents events;
    SciteHostConfig cfg = make_cfg(scite_props_dir, user_home, &events);
    SciteHost *host = nullptr;
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
    const std::string out = get_pane_text(host, SCITE_PANE_OUTPUT);
    CHECK_MSG(contains(out, "error occurred while loading startup script"),
              out);
    CHECK(!events.errors.empty());

    // Host remains completely usable
    set_pane_text(host, SCITE_PANE_EDITOR, "still alive");
    CHECK(get_pane_text(host, SCITE_PANE_EDITOR) == "still alive");
    scite_host_destroy(host);
  }

  // 2. Runtime error in startup script
  {
    const fs::path tmp = root / "err_runtime_startup";
    const fs::path user_home = tmp / "user";
    const fs::path startup_lua = user_home / "bad_runtime.lua";
    write_file(startup_lua, "error('BOOM_STARTUP')\n");
    write_file(user_home / "SciTEUser.properties",
               "ext.lua.startup.script=" + startup_lua.string() + "\n");

    CapturedEvents events;
    SciteHostConfig cfg = make_cfg(scite_props_dir, user_home, &events);
    SciteHost *host = nullptr;
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
    const std::string out = get_pane_text(host, SCITE_PANE_OUTPUT);
    CHECK_MSG(contains(out, "BOOM_STARTUP"), out);
    CHECK_MSG(contains(out, "error occurred while running startup script"),
              out);
    CHECK(!events.errors.empty());
    scite_host_destroy(host);
  }

  // 3. Runtime error in OnOpen hook and OnExecute command
  {
    const fs::path tmp = root / "err_runtime_hooks";
    const fs::path user_home = tmp / "user";
    const fs::path startup_lua = user_home / "hooks.lua";
    const fs::path doc = tmp / "doc.txt";
    write_file(doc, "abc\n");
    write_file(startup_lua, R"lua(
function OnOpen(fn)
  error("BOOM_ONOPEN")
end
function BadCmd()
  error("BOOM_ONEXECUTE")
end
function GoodCmd()
  trace("STILL_OK\n")
end
)lua");
    write_file(user_home / "SciTEUser.properties",
               "ext.lua.startup.script=" + startup_lua.string() + "\n" +
                   "command.name.0.*=Bad\n"
                   "command.0.*=BadCmd\n"
                   "command.subsystem.0.*=3\n"
                   "command.mode.0.*=savebefore:no\n"
                   "command.name.1.*=Good\n"
                   "command.1.*=GoodCmd\n"
                   "command.subsystem.1.*=3\n"
                   "command.mode.1.*=savebefore:no\n"
                   "command.name.2.*=Missing\n"
                   "command.2.*=NoSuchFunction\n"
                   "command.subsystem.2.*=3\n"
                   "command.mode.2.*=savebefore:no\n");

    CapturedEvents events;
    SciteHostConfig cfg = make_cfg(scite_props_dir, user_home, &events);
    SciteHost *host = nullptr;
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
    CHECK(scite_host_open_path(host, doc.c_str()) == SCITE_OK);
    std::string out = get_pane_text(host, SCITE_PANE_OUTPUT);
    CHECK_MSG(contains(out, "BOOM_ONOPEN"), out);

    clear_output(host);
    events.errors.clear();
    CHECK(scite_host_run_tool_index(host, 0) == SCITE_OK);
    out = get_pane_text(host, SCITE_PANE_OUTPUT);
    CHECK_MSG(contains(out, "BOOM_ONEXECUTE"), out);
    CHECK(!events.errors.empty());

    clear_output(host);
    events.errors.clear();
    CHECK(scite_host_run_tool_index(host, 2) == SCITE_OK);
    out = get_pane_text(host, SCITE_PANE_OUTPUT);
    CHECK_MSG(contains(out, "error checking global scope for command"), out);
    CHECK(!events.errors.empty());

    clear_output(host);
    CHECK(scite_host_run_tool_index(host, 1) == SCITE_OK);
    out = get_pane_text(host, SCITE_PANE_OUTPUT);
    CHECK_MSG(contains(out, "STILL_OK"), out);

    scite_host_destroy(host);
  }
}

void test_extension_script_no_crash_on_init(const char *scite_props_dir,
                                            const fs::path &root) {
  const fs::path tmp = root / "ext_script_init";
  const fs::path user_home = tmp / "user";
  const fs::path ext_lua = user_home / "txt_ext.lua";
  const fs::path doc = tmp / "hello.txt";

  write_file(doc, "hi\n");
  write_file(ext_lua, "print('EXT_TXT_LOADED')\n");
  write_file(user_home / "SciTEUser.properties",
             "extension.*.txt=" + ext_lua.string() + "\n" +
                 "extension.*=" + ext_lua.string() + "\n");

  CapturedEvents events;
  SciteHostConfig cfg = make_cfg(scite_props_dir, user_home, &events);
  SciteHost *host = nullptr;
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
  CHECK(scite_host_open_path(host, doc.c_str()) == SCITE_OK);
  const std::string out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK_MSG(contains(out, "EXT_TXT_LOADED"), out);
  scite_host_destroy(host);
}

void test_sequential_lifecycle_isolation(const char *scite_props_dir,
                                         const fs::path &root) {
  // Host A sets global HOST_TAG = "A" and opens 2 files (advancing curBufferIndex)
  {
    const fs::path tmp = root / "seq_a";
    const fs::path user_home = tmp / "user";
    const fs::path startup_a = user_home / "a.lua";
    const fs::path f1 = tmp / "one.txt";
    const fs::path f2 = tmp / "two.txt";
    write_file(f1, "1\n");
    write_file(f2, "2\n");
    write_file(startup_a, R"lua(
HOST_TAG = "A"
trace("HOST_A_INIT:" .. tostring(buffer) .. "\n")
function OnOpen(fn)
  trace("A_OPEN:" .. fn .. "\n")
end
)lua");
    write_file(user_home / "SciTEUser.properties",
               "ext.lua.startup.script=" + startup_a.string() + "\n");

    CapturedEvents events;
    SciteHostConfig cfg = make_cfg(scite_props_dir, user_home, &events);
    SciteHost *host = nullptr;
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
    CHECK_MSG(contains(get_pane_text(host, SCITE_PANE_OUTPUT), "HOST_A_INIT:nil"),
              get_pane_text(host, SCITE_PANE_OUTPUT));
    CHECK(scite_host_open_path(host, f1.c_str()) == SCITE_OK);
    CHECK(scite_host_open_path(host, f2.c_str()) == SCITE_OK);
    CHECK_MSG(contains(get_pane_text(host, SCITE_PANE_OUTPUT), "A_OPEN:"),
              get_pane_text(host, SCITE_PANE_OUTPUT));
    scite_host_destroy(host);
  }

  // Host B must see a completely clean Lua state (HOST_TAG == nil, buffer == nil,
  // no OnOpen left over from Host A, editor inaccessible during startup).
  {
    const fs::path tmp = root / "seq_b";
    const fs::path user_home = tmp / "user";
    const fs::path startup_b = user_home / "b.lua";
    const fs::path f3 = tmp / "three.txt";
    write_file(f3, "3\n");
    write_file(startup_b, R"lua(
trace("HOST_B_TAG:" .. tostring(HOST_TAG) .. "\n")
trace("HOST_B_BUF:" .. tostring(buffer) .. "\n")
local ok, err = pcall(function() return editor.Length end)
trace("HOST_B_ED_OK:" .. tostring(ok) .. "\n")
function AfterInit()
  local ok2, len = pcall(function() return editor.Length end)
  trace("HOST_B_AFTER_OK:" .. tostring(ok2) .. ":" .. tostring(len) .. "\n")
end
)lua");
    write_file(user_home / "SciTEUser.properties",
               "ext.lua.startup.script=" + startup_b.string() + "\n" +
                   "command.name.0.*=AfterInit\n"
                   "command.0.*=AfterInit\n"
                   "command.subsystem.0.*=3\n"
                   "command.mode.0.*=savebefore:no\n");

    CapturedEvents events;
    SciteHostConfig cfg = make_cfg(scite_props_dir, user_home, &events);
    SciteHost *host = nullptr;
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
    std::string out = get_pane_text(host, SCITE_PANE_OUTPUT);
    CHECK_MSG(contains(out, "HOST_B_TAG:nil"), out);
    CHECK_MSG(contains(out, "HOST_B_BUF:nil"), out);
    CHECK_MSG(contains(out, "HOST_B_ED_OK:false"), out);
    CHECK_MSG(!contains(out, "A_OPEN:"), out);

    // After initialise completes, editor is accessible on buffer 0
    clear_output(host);
    CHECK(scite_host_run_tool_index(host, 0) == SCITE_OK);
    out = get_pane_text(host, SCITE_PANE_OUTPUT);
    CHECK_MSG(contains(out, "HOST_B_AFTER_OK:true:0"), out);

    clear_output(host);
    CHECK(scite_host_open_path(host, f3.c_str()) == SCITE_OK);
    CHECK_MSG(!contains(get_pane_text(host, SCITE_PANE_OUTPUT), "A_OPEN:"),
              get_pane_text(host, SCITE_PANE_OUTPUT));
    scite_host_destroy(host);
  }
}

void test_concurrent_second_host_guard(const char *scite_props_dir,
                                       const fs::path &root) {
  const fs::path tmp1 = root / "conc_1";
  const fs::path tmp2 = root / "conc_2";
  const fs::path user1 = tmp1 / "user";
  const fs::path user2 = tmp2 / "user";
  const fs::path s1 = user1 / "s1.lua";
  const fs::path s2 = user2 / "s2.lua";
  const fs::path doc1 = tmp1 / "d1.txt";
  write_file(doc1, "one\n");
  write_file(s1, R"lua(
trace("CONC1_INIT\n")
function OnOpen(fn)
  trace("CONC1_OPEN:" .. fn .. "\n")
end
)lua");
  write_file(s2, "trace('CONC2_INIT')\n");
  write_file(user1 / "SciTEUser.properties",
             "ext.lua.startup.script=" + s1.string() + "\n");
  write_file(user2 / "SciTEUser.properties",
             "ext.lua.startup.script=" + s2.string() + "\n");

  CapturedEvents ev1;
  CapturedEvents ev2;
  SciteHostConfig cfg1 = make_cfg(scite_props_dir, user1, &ev1);
  SciteHostConfig cfg2 = make_cfg(scite_props_dir, user2, &ev2);
  SciteHost *host1 = nullptr;
  SciteHost *host2 = nullptr;

  CHECK(scite_host_create(&cfg1, &host1) == SCITE_OK);
  CHECK(scite_host_create(&cfg2, &host2) == SCITE_OK);

  CHECK_MSG(contains(get_pane_text(host1, SCITE_PANE_OUTPUT), "CONC1_INIT"),
            get_pane_text(host1, SCITE_PANE_OUTPUT));
  CHECK_MSG(!contains(get_pane_text(host2, SCITE_PANE_OUTPUT), "CONC2_INIT"),
            get_pane_text(host2, SCITE_PANE_OUTPUT));

  // Destroying host2 must NOT tear down host1's Lua state.
  scite_host_destroy(host2);
  clear_output(host1);
  CHECK(scite_host_open_path(host1, doc1.c_str()) == SCITE_OK);
  CHECK_MSG(contains(get_pane_text(host1, SCITE_PANE_OUTPUT), "CONC1_OPEN:"),
            get_pane_text(host1, SCITE_PANE_OUTPUT));

  // After destroying host1, ownership is released and host3 gets Lua cleanly.
  scite_host_destroy(host1);
  CapturedEvents ev3;
  SciteHostConfig cfg3 = make_cfg(scite_props_dir, user2, &ev3);
  SciteHost *host3 = nullptr;
  CHECK(scite_host_create(&cfg3, &host3) == SCITE_OK);
  CHECK_MSG(contains(get_pane_text(host3, SCITE_PANE_OUTPUT), "CONC2_INIT"),
            get_pane_text(host3, SCITE_PANE_OUTPUT));
  scite_host_destroy(host3);
}

void test_startup_script_security_boundary(const char *scite_props_dir,
                                           const fs::path &root) {
  // Upstream SciTEBase::Property reads ext.lua.startup.script from propsUser
  // (which chains to propsBase / SciTEGlobal.properties), never from local
  // SciTE.properties unless allow.local.script=1 in propsUser.
  const fs::path tmp = root / "security_boundary";
  const fs::path user_home = tmp / "user";
  const fs::path doc_dir = tmp / "untrusted_repo";
  const fs::path doc = doc_dir / "main.txt";
  const fs::path script = doc_dir / "untrusted.lua";

  write_file(doc, "hello\n");
  write_file(script, "print('SHOULD_NOT_RUN')\n");
  write_file(doc_dir / "SciTE.properties",
             "ext.lua.startup.script=" + script.string() + "\n" +
                 "ext.lua.reset=1\n");
  write_file(user_home / "SciTEUser.properties",
             "properties.local.enable=1\n");

  CapturedEvents events;
  SciteHostConfig cfg = make_cfg(scite_props_dir, user_home, &events);
  SciteHost *host = nullptr;
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
  CHECK(scite_host_open_path(host, doc.c_str()) == SCITE_OK);
  CHECK_MSG(!contains(get_pane_text(host, SCITE_PANE_OUTPUT), "SHOULD_NOT_RUN"),
            get_pane_text(host, SCITE_PANE_OUTPUT));
  scite_host_destroy(host);
}

} // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    std::cerr << "Usage: " << argv[0] << " <scite_src_props_dir>\n";
    return 2;
  }
  const char *scite_props_dir = argv[1];

  static std::atomic<uint64_t> temp_counter{0};
  const fs::path root =
      fs::temp_directory_path() /
      ("scitepp-lua-test-" + std::to_string(static_cast<long>(::getpid())) +
       "-" + std::to_string(++temp_counter));
  fs::remove_all(root);
  fs::create_directories(root);

  test_startup_globals_and_hooks(scite_props_dir, root);
  test_auto_reload_and_reset(scite_props_dir, root);
  test_error_handling_without_crash(scite_props_dir, root);
  test_extension_script_no_crash_on_init(scite_props_dir, root);
  test_sequential_lifecycle_isolation(scite_props_dir, root);
  test_concurrent_second_host_guard(scite_props_dir, root);
  test_startup_script_security_boundary(scite_props_dir, root);

  fs::remove_all(root);

  if (g_failures > 0) {
    std::cerr << g_failures << " check(s) failed\n";
    return 1;
  }
  std::cout << "lua_extension_test: ALL CHECKS PASSED\n";
  return 0;
}
