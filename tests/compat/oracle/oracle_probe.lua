-- Upstream SciTE 5.7.0 (GTK) differential oracle probe script.
-- Loaded via ext.lua.startup.script inside SciTEUser.properties ($SciTE_USERHOME).
-- Controlled via environment variables:
--   ORACLE_MODE         properties | languages | languages_rust | find_replace | lua | session
--   ORACLE_OUT_DIR      directory to write normalized *.golden snapshots
--   ORACLE_FIXTURES_DIR directory containing language fixture files
--   ORACLE_WORK_DIR     isolated scratch directory for session/lua fixtures

local OUT_DIR = os.getenv("ORACLE_OUT_DIR") or "."
local FIXTURES_DIR = os.getenv("ORACLE_FIXTURES_DIR") or "."
local WORK_DIR = os.getenv("ORACLE_WORK_DIR") or "."
local MODE = os.getenv("ORACLE_MODE") or ""

-- Standard Scintilla constants (from scintilla/include/Scintilla.h)
local SCFIND_NONE = 0x0
local SCFIND_WHOLEWORD = 0x2
local SCFIND_MATCHCASE = 0x4
local SCFIND_WORDSTART = 0x00100000
local SCFIND_REGEXP = 0x00200000

local FOLD_LEVEL_BASE = 0x400
local FOLD_LEVEL_HEADER_FLAG = 0x2000
local FOLD_LEVEL_NUMBER_MASK = 0x0FFF

-- Capture Lua startup-time invariants inside UIAvailable() before any buffer opens.
local STARTUP_LUA_VERSION = _VERSION
local STARTUP_BUFFER_IS_NIL = (buffer == nil)
local STARTUP_EDITOR_OK = pcall(function() return editor.Length end)
local STARTUP_PROPS_SET_OK = false
if MODE == "lua" then
  props["oracle.lua.startup"] = "ran"
  STARTUP_PROPS_SET_OK = (props["oracle.lua.startup"] == "ran")
  props["oracle.lua.temp"] = "ephemeral"
  props["oracle.lua.temp"] = nil
end

local LUA_EVENTS = {}
if MODE == "lua" then
  function OnOpen(fn)
    LUA_EVENTS[#LUA_EVENTS + 1] = "OnOpen:" .. fn:match("([^/]+)$")
  end
  function OnSave(fn)
    LUA_EVENTS[#LUA_EVENTS + 1] = "OnSave:" .. fn:match("([^/]+)$")
  end
end

local function write_golden(rel_path, header, kv_list)
  local full = OUT_DIR .. "/" .. rel_path
  local f, err = io.open(full, "wb")
  if not f then
    io.stderr:write("oracle_probe.lua: failed to open " .. full .. ": " .. tostring(err) .. "\n")
    os.exit(2)
  end
  f:write("# " .. header .. "\n")
  for _, pair in ipairs(kv_list) do
    f:write(pair[1] .. "=" .. tostring(pair[2]) .. "\n")
  end
  f:flush()
  f:close()
end

local function read_all(path)
  local f = io.open(path, "rb")
  if not f then return "" end
  local data = f:read("*a")
  f:close()
  return data
end

local function has_word(haystack, needle)
  for tok in haystack:gmatch("%S+") do
    if tok == needle then
      return "1"
    end
  end
  return "0"
end

local function prop_or_empty(k)
  local v = props[k]
  if v == nil then return "" end
  return v
end

-- ---------------------------------------------------------------------------
-- Mode: properties
-- ---------------------------------------------------------------------------
function OracleProperties()
  local excludes = prop_or_empty("imports.exclude")
  local js_pats = prop_or_empty("file.patterns.js")
  local kv = {
    { "buffers", prop_or_empty("buffers") },
    { "tabsize", prop_or_empty("tabsize") },
    { "indent.size", prop_or_empty("indent.size") },
    { "use.tabs", prop_or_empty("use.tabs") },
    { "fold", prop_or_empty("fold") },
    { "indent.automatic", prop_or_empty("indent.automatic") },
    { "file.size.large", prop_or_empty("file.size.large") },
    { "file.size.no.styles", prop_or_empty("file.size.no.styles") },
    { "file.patterns.js.has_ts", js_pats:find("*.ts", 1, true) and "1" or "0" },
    { "lexer.*.ts", prop_or_empty("lexer.*.ts") },
    { "imports.exclude.has_rust", has_word(excludes, "rust") },
    { "oracle.base", prop_or_empty("oracle.base") },
    { "oracle.override", prop_or_empty("oracle.override") },
    { "oracle.expanded", prop_or_empty("oracle.expanded") },
    { "oracle.user_only", prop_or_empty("oracle.user_only") },
    -- Platform-default divergence probes (allowlisted EXC-004 / EXC-005)
    { "background.open.size", prop_or_empty("background.open.size") },
    { "background.save.size", prop_or_empty("background.save.size") },
    { "session.bookmarks", prop_or_empty("session.bookmarks") },
    { "session.folds", prop_or_empty("session.folds") },
    { "properties.local.enable", prop_or_empty("properties.local.enable") },
  }
  write_golden("properties.golden", "SciTE++ Compatibility Suite normalized properties golden", kv)
  os.exit(0)
end

-- ---------------------------------------------------------------------------
-- Mode: languages / languages_rust
-- Must stay in lockstep with tests/compat/lang_matrix_test.cpp and oracle_dump.cpp.
-- ---------------------------------------------------------------------------
local LANG_SPECS = {
  { id = "c", file = "sample.c", exc = "", rust_only = false, probes = {
    { "comment_block", "/* block note */" },
    { "comment_line", "// line note" },
    { "keyword", "int " },
    { "string", '"hello"' },
    { "number", "42" },
  }},
  { id = "cpp", file = "sample.cpp", exc = "", rust_only = false, probes = {
    { "comment", "// note" },
    { "keyword", "int " },
    { "string", '"hi"' },
    { "number", "42" },
  }},
  { id = "python", file = "sample.py", exc = "", rust_only = false, probes = {
    { "comment", "# note" },
    { "keyword", "def " },
    { "number", "42" },
    { "string", '"hi"' },
  }},
  { id = "javascript", file = "sample.js", exc = "", rust_only = false, probes = {
    { "comment", "// note" },
    { "keyword", "function " },
    { "string", '"hi"' },
    { "number", "42" },
  }},
  { id = "typescript", file = "sample.ts", exc = "", rust_only = false, probes = {
    { "comment", "// note" },
    { "keyword", "function " },
    { "string", '"hi"' },
    { "number", "42" },
  }},
  { id = "rust", file = "sample.rs", exc = "EXC-004", rust_only = true, probes = {
    { "comment", "// note" },
    { "keyword", "fn " },
    { "number", "42" },
    { "string", '"hi"' },
  }},
  { id = "go", file = "sample.go", exc = "", rust_only = false, probes = {
    { "comment", "// note" },
    { "keyword", "func " },
    { "string", '"hi"' },
    { "number", "42" },
  }},
  { id = "java", file = "sample.java", exc = "", rust_only = false, probes = {
    { "comment", "// note" },
    { "keyword", "public " },
    { "string", '"hi"' },
    { "number", "42" },
  }},
  { id = "csharp", file = "sample.cs", exc = "", rust_only = false, probes = {
    { "comment", "// note" },
    { "keyword", "public " },
    { "string", '"hi"' },
    { "number", "42" },
  }},
  { id = "html", file = "sample.html", exc = "", rust_only = false, probes = {
    { "comment", "<!-- note -->" },
    { "tag", "html" },
    { "attribute", "class" },
    { "string", '"lead"' },
    { "number", "42" },
  }},
  { id = "css", file = "sample.css", exc = "", rust_only = false, probes = {
    { "comment", "/* note */" },
    { "tag", "body" },
    { "property", "content" },
    { "string", '"hi"' },
    { "value", "42px" },
  }},
  { id = "json", file = "sample.json", exc = "", rust_only = false, probes = {
    { "property", '"name"' },
    { "string", '"scite"' },
    { "number", "42" },
    { "keyword", "true" },
  }},
  { id = "yaml", file = "sample.yaml", exc = "", rust_only = false, probes = {
    { "comment", "# note" },
    { "identifier", "service" },
    { "text", '"scite"' },
    { "number", "42" },
    { "keyword", "true" },
  }},
  { id = "markdown", file = "sample.md", exc = "", rust_only = false, probes = {
    { "heading", "# Title" },
    { "strong", "**bold**" },
    { "code", "`code`" },
    { "ulist", "- item one" },
  }},
  { id = "sql", file = "sample.sql", exc = "", rust_only = false, probes = {
    { "comment", "-- note" },
    { "keyword", "SELECT" },
    { "string", "'hi'" },
    { "number", "42" },
  }},
  { id = "bash", file = "sample.sh", exc = "", rust_only = false, probes = {
    { "comment", "# note" },
    { "keyword", "if " },
    { "string", '"hi"' },
    { "number", "42" },
  }},
  { id = "plain", file = "sample.txt", exc = "", rust_only = false, probes = {
    { "text", "plain line one" },
    { "number_literal", "42" },
    { "string_literal", '"hi"' },
  }},
}

local function dump_lang_spec(spec)
  local path = FIXTURES_DIR .. "/" .. spec.file
  local src = read_all(path)
  scite.Open(path)
  editor:Colourise(0, -1)

  local kv = {
    { "id", spec.id },
    { "file", spec.file },
    { "lexer", editor.LexerLanguage },
    { "exception", spec.exc },
  }

  for _, probe in ipairs(spec.probes) do
    local s = src:find(probe[2], 1, true)
    local style = -1
    if s then
      style = editor.StyleAt[s - 1]
    end
    kv[#kv + 1] = { "probe." .. probe[1], style }
  end

  local line_count = editor.LineCount
  local doc_len = editor.Length
  for line = 0, line_count - 1 do
    local line_start = editor:PositionFromLine(line)
    local line_end = editor.LineEndPosition[line]
    if not (line == line_count - 1 and line_start == doc_len) then
      local raw_level = editor.FoldLevel[line]
      local depth = (raw_level & FOLD_LEVEL_NUMBER_MASK) - FOLD_LEVEL_BASE
      local is_header = ((raw_level & FOLD_LEVEL_HEADER_FLAG) ~= 0)
      kv[#kv + 1] = { "fold." .. line, depth .. ":" .. (is_header and "H" or "-") }

      local runs = {}
      local cur = line_start
      while cur < line_end do
        local st = editor.StyleAt[cur]
        local fin = cur + 1
        while fin < line_end and editor.StyleAt[fin] == st do
          fin = fin + 1
        end
        runs[#runs + 1] = (cur - line_start) .. "-" .. (fin - line_start) .. ":" .. st
        cur = fin
      end
      kv[#kv + 1] = { "runs." .. line, table.concat(runs, ",") }
    end
  end

  write_golden(
    "languages/" .. spec.id .. ".golden",
    "SciTE++ Compatibility Suite normalized language golden (" .. spec.id .. ")",
    kv
  )
end

function OracleLanguages()
  local want_rust = (MODE == "languages_rust")
  for _, spec in ipairs(LANG_SPECS) do
    if spec.rust_only == want_rust then
      dump_lang_spec(spec)
    end
  end
  os.exit(0)
end

-- ---------------------------------------------------------------------------
-- Mode: find_replace
-- ---------------------------------------------------------------------------
local function find_span(needle, flags, start_pos, end_pos)
  local s, e = editor:findtext(needle, flags, start_pos, end_pos)
  if s == nil then return "none" end
  return s .. "-" .. e
end

local function replace_all_in_range(needle, replacement, flags, start_pos, end_pos, is_re)
  local count = 0
  local cur = start_pos
  local limit = end_pos
  while cur <= limit do
    editor.SearchFlags = flags
    editor:SetTargetRange(cur, limit)
    local found = editor:SearchInTarget(needle)
    if found < 0 then break end
    local mstart = editor.TargetStart
    local mend = editor.TargetEnd
    local delta
    if is_re then
      local rlen = editor:ReplaceTargetRE(replacement)
      delta = rlen - (mend - mstart)
    else
      local rlen = editor:ReplaceTarget(replacement)
      delta = rlen - (mend - mstart)
    end
    limit = limit + delta
    cur = mend + delta
    if mend == mstart then cur = cur + 1 end
    count = count + 1
  end
  return count
end

function OracleFindReplace()
  local doc = "Alpha scatter cat caterpillar alpha\nitem123 a\tb end\n"
  editor:SetText(doc)
  local kv = {
    { "find.ci", find_span("alpha", SCFIND_NONE, 0, #doc) },
    { "find.cs", find_span("alpha", SCFIND_MATCHCASE, 0, #doc) },
    { "find.whole_word", find_span("cat", SCFIND_WHOLEWORD, 0, #doc) },
    { "find.word_start_1", find_span("cat", SCFIND_WORDSTART, 0, #doc) },
    { "find.word_start_2", find_span("cat", SCFIND_WORDSTART, 18, #doc) },
    { "find.regex", find_span("item[0-9]+", SCFIND_REGEXP, 0, #doc) },
    { "find.tab_escape", find_span("a\tb", SCFIND_NONE, 0, #doc) },
    { "find.absent", find_span("definitely-absent-token", SCFIND_NONE, 0, #doc) },
  }

  local ww_doc = "cat scatter CAT cat"
  editor:SetText(ww_doc)
  local ww_count = replace_all_in_range("cat", "dog", SCFIND_WHOLEWORD, 0, #ww_doc, false)
  kv[#kv + 1] = { "replace.whole_word.count", ww_count }
  kv[#kv + 1] = { "replace.whole_word.text", editor:textrange(0, editor.Length) }

  local re_doc = "a=1 b=22 c=333"
  editor:SetText(re_doc)
  local re_count = replace_all_in_range("\\([a-z]+\\)=\\([0-9]+\\)", "\\2:\\1", SCFIND_REGEXP, 0, #re_doc, true)
  kv[#kv + 1] = { "replace.regex.count", re_count }
  kv[#kv + 1] = { "replace.regex.text", editor:textrange(0, editor.Length) }

  local sel_doc = "foo [foo foo] foo"
  editor:SetText(sel_doc)
  local sel_start = sel_doc:find("[", 1, true) - 1
  local sel_end = sel_doc:find("]", 1, true)
  local sel_count = replace_all_in_range("foo", "BAR", SCFIND_NONE, sel_start, sel_end, false)
  kv[#kv + 1] = { "replace.in_selection.count", sel_count }
  kv[#kv + 1] = { "replace.in_selection.text", editor:textrange(0, editor.Length) }

  write_golden("find_replace.golden", "SciTE++ Compatibility Suite normalized find/replace golden", kv)
  os.exit(0)
end

-- ---------------------------------------------------------------------------
-- Mode: lua
-- ---------------------------------------------------------------------------
function OracleLua()
  local orig_len = editor.Length
  editor:append("LUA_ADDED\n")
  local fstart, fend = editor:findtext("LUA_ADDED", SCFIND_NONE, 0, editor.Length)
  local cname = scite.ConstantName(2006) -- SCI_GETLENGTH
  local sent_len = scite.SendEditor(2006)

  local match_count = 0
  for m in editor:match("alpha") do
    m:replace("OMEGA")
    match_count = match_count + 1
  end

  local kv = {
    { "lua.version", STARTUP_LUA_VERSION:match("^(Lua %d+%.%d+)") or STARTUP_LUA_VERSION },
    { "startup.buffer_is_nil", STARTUP_BUFFER_IS_NIL and "1" or "0" },
    { "startup.editor_accessible", STARTUP_EDITOR_OK and "1" or "0" },
    { "startup.props_set_ok", STARTUP_PROPS_SET_OK and "1" or "0" },
    { "startup.temp_key_cleared", (props["oracle.lua.temp"] == "" or props["oracle.lua.temp"] == nil) and "1" or "0" },
    { "hook.on_open", table.concat(LUA_EVENTS, ",") },
    { "editor.orig_len", orig_len },
    { "editor.find_added", (fstart and fend) and (fstart .. "-" .. fend) or "none" },
    { "scite.const_name_2006", cname },
    { "scite.send_get_length", sent_len },
    { "editor.match_replace_count", match_count },
    { "editor.final_text", editor:textrange(0, editor.Length):gsub("\r?\n", "\\n") },
  }
  write_golden("lua.golden", "SciTE++ Compatibility Suite normalized lua golden", kv)
  os.exit(0)
end

-- ---------------------------------------------------------------------------
-- Mode: session (two-process round-trip using upstream SaveSessionFile / LoadSessionFile)
-- ---------------------------------------------------------------------------
function OracleSessionPrepFirst()
  editor:Colourise(0, -1)
  editor:MarkerAdd(5, 1) -- markerBookmark = 1
  editor:ToggleFold(1)
  local src = editor:textrange(0, editor.Length)
  local caret = src:find("return 2;", 1, true) - 1
  editor:GotoPos(caret)
end

function OracleSessionPrepSecond()
  editor:Colourise(0, -1)
  editor:MarkerAdd(1, 1)
  editor:ToggleFold(0)
  local src = editor:textrange(0, editor.Length)
  local caret = src:find("return msg", 1, true) - 1
  editor:GotoPos(caret)
end

local function replace_literal(s, from, to)
  local out = {}
  local pos = 1
  local from_len = #from
  if from_len == 0 then return s end
  while true do
    local s_idx, e_idx = s:find(from, pos, true)
    if not s_idx then
      out[#out + 1] = s:sub(pos)
      break
    end
    out[#out + 1] = s:sub(pos, s_idx - 1)
    out[#out + 1] = to
    pos = e_idx + 1
  end
  return table.concat(out)
end

function OracleSessionDumpAndExit()
  local session_path = WORK_DIR .. "/workspace.session"
  local raw = read_all(session_path)
  local kv = {}
  for line in raw:gmatch("[^\r\n]+") do
    local k, v = line:match("^([^=]+)=(.*)$")
    if k and k:match("^buffer%.") then
      v = replace_literal(v, WORK_DIR, "<WORK_DIR>")
      kv[#kv + 1] = { "saved." .. k, v }
    end
  end
  write_golden("session.golden", "SciTE++ Compatibility Suite normalized session golden", kv)
  os.exit(0)
end

function OracleSessionVerifyReload()
  local f0_name = props["FileNameExt"]
  local f0_caret = editor.CurrentPos
  local f0_bm = (editor:MarkerGet(5) & (1 << 1)) ~= 0 and "1" or "0"
  local f0_fold = editor.FoldExpanded[1] and "1" or "0"

  -- Switch to buffer 1 (IDM_BUFFER + 1 = 1201)
  scite.MenuCommand(1201)
  local f1_name = props["FileNameExt"]
  local f1_caret = editor.CurrentPos
  local f1_bm = (editor:MarkerGet(1) & (1 << 1)) ~= 0 and "1" or "0"
  local f1_fold = editor.FoldExpanded[0] and "1" or "0"

  local f = io.open(OUT_DIR .. "/session.golden", "ab")
  if not f then os.exit(2) end
  f:write("reload.buf0.name=" .. f0_name .. "\n")
  f:write("reload.buf0.caret=" .. f0_caret .. "\n")
  f:write("reload.buf0.bookmark5=" .. f0_bm .. "\n")
  f:write("reload.buf0.fold1_expanded=" .. f0_fold .. "\n")
  f:write("reload.buf1.name=" .. f1_name .. "\n")
  f:write("reload.buf1.caret=" .. f1_caret .. "\n")
  f:write("reload.buf1.bookmark1=" .. f1_bm .. "\n")
  f:write("reload.buf1.fold0_expanded=" .. f1_fold .. "\n")
  f:flush()
  f:close()
  os.exit(0)
end
