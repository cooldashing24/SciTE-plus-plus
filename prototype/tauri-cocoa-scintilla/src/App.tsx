import { useEffect, useRef, useState } from "react";
import { invoke } from "@tauri-apps/api/core";
import { listen } from "@tauri-apps/api/event";

interface HostState {
  filePath: string;
  lexerName: string;
  dirty: boolean;
  editorFocused: boolean;
  byteLength: number;
  lineCount: number;
  appkitX: number;
  appkitY: number;
  appkitW: number;
  appkitH: number;
  contentFlipped: boolean;
  lastError: string;
}

const INITIAL_STATE: HostState = {
  filePath: "",
  lexerName: "cpp",
  dirty: false,
  editorFocused: false,
  byteLength: 0,
  lineCount: 0,
  appkitX: 0,
  appkitY: 0,
  appkitW: 0,
  appkitH: 0,
  contentFlipped: false,
  lastError: "",
};

export default function App() {
  const editorHostRef = useRef<HTMLDivElement>(null);
  const [hostState, setHostState] = useState<HostState>(INITIAL_STATE);
  const [startupMs, setStartupMs] = useState<number | null>(null);
  const [findQuery, setFindQuery] = useState("");

  useEffect(() => {
    let unlistenState: (() => void) | undefined;
    let unlistenReady: (() => void) | undefined;

    const sendRect = () => {
      const el = editorHostRef.current;
      if (!el) return;
      const r = el.getBoundingClientRect();
      invoke("set_container_rect", {
        x: r.left,
        y: r.top,
        width: r.width,
        height: r.height,
        viewportW: window.innerWidth,
        viewportH: window.innerHeight,
      }).catch(console.error);
    };

    listen<HostState>("host-state", (e) => {
      setHostState(e.payload);
    }).then((fn) => {
      unlistenState = fn;
    });

    listen<number>("host-ready", (e) => {
      setStartupMs(e.payload);
    }).then((fn) => {
      unlistenReady = fn;
    });

    invoke<number | null>("get_startup_ms")
      .then((ms) => {
        if (ms !== null) setStartupMs(ms);
      })
      .catch(console.error);

    sendRect();
    const ro = new ResizeObserver(sendRect);
    if (editorHostRef.current) ro.observe(editorHostRef.current);
    window.addEventListener("resize", sendRect);

    return () => {
      ro.disconnect();
      window.removeEventListener("resize", sendRect);
      unlistenState?.();
      unlistenReady?.();
    };
  }, []);

  const fileName = hostState.filePath
    ? hostState.filePath.split("/").pop()
    : "untitled.cpp";

  return (
    <div
      style={{
        display: "flex",
        flexDirection: "column",
        width: "100vw",
        height: "100vh",
        overflow: "hidden",
        margin: 0,
        fontFamily: "-apple-system, BlinkMacSystemFont, sans-serif",
        fontSize: 12,
        background: "#eceef2",
        color: "#1f2937",
      }}
    >
      <div
        style={{
          display: "flex",
          alignItems: "center",
          gap: 8,
          height: 40,
          padding: "0 10px",
          borderBottom: "1px solid #d1d5db",
          flexShrink: 0,
          boxSizing: "border-box",
          whiteSpace: "nowrap",
        }}
      >
        <button onClick={() => invoke("open_file")}>Open…</button>
        <button onClick={() => invoke("save_file")}>Save</button>
        <button onClick={() => invoke("save_file_as")}>Save As…</button>

        <select
          aria-label="Lexer"
          value={hostState.lexerName}
          onChange={(e) => invoke("set_lexer", { name: e.target.value })}
        >
          <option value="cpp">C++</option>
          <option value="python">Python</option>
          <option value="rust">Rust</option>
          <option value="null">Plain</option>
        </select>

        <input
          type="text"
          placeholder="Find (Enter)"
          value={findQuery}
          onChange={(e) => setFindQuery(e.target.value)}
          onKeyDown={(e) => {
            if (e.key === "Enter" && findQuery.length > 0) {
              e.preventDefault();
              invoke("find_next", { query: findQuery });
            }
          }}
          style={{ width: 150, padding: "2px 6px", fontSize: 12 }}
        />

        <button onClick={() => invoke("focus_editor")}>Focus Editor</button>

        <span
          style={{
            marginLeft: "auto",
            color: "#4b5563",
            overflow: "hidden",
            textOverflow: "ellipsis",
          }}
        >
          <strong>
            {fileName}
            {hostState.dirty ? " *" : ""}
          </strong>
          {" | "}
          focus: {hostState.editorFocused ? "Scintilla" : "WebView"}
          {" | "}
          {hostState.lineCount}L/{hostState.byteLength}B
          {" | "}
          {startupMs !== null ? `boot ${startupMs.toFixed(1)}ms` : "boot …"}
        </span>
      </div>

      {/* Reserved container rect occupied by the native Cocoa ScintillaView */}
      <div
        ref={editorHostRef}
        style={{
          flex: 1,
          position: "relative",
          background: "#f9fafb",
          display: "flex",
          alignItems: "center",
          justifyContent: "center",
          color: "#9ca3af",
          userSelect: "none",
        }}
      >
        Native ScintillaView host rect (if you see this text, NSView attach failed)
      </div>

      <div
        style={{
          display: "flex",
          alignItems: "center",
          justifyContent: "space-between",
          height: 22,
          padding: "0 10px",
          borderTop: "1px solid #d1d5db",
          fontSize: 11,
          color: "#4b5563",
          flexShrink: 0,
          boxSizing: "border-box",
          whiteSpace: "nowrap",
        }}
      >
        <span>
          AppKit rect: ({hostState.appkitX}, {hostState.appkitY}){" "}
          {hostState.appkitW}×{hostState.appkitH} (flipped:{" "}
          {String(hostState.contentFlipped)})
        </span>
        <span style={{ color: hostState.lastError ? "#b91c1c" : "#065f46" }}>
          {hostState.lastError || "PROTOTYPE — zero keystroke/buffer IPC"}
        </span>
      </div>
    </div>
  );
}
