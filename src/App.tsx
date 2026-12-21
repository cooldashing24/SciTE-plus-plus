import {
  useCallback,
  useEffect,
  useMemo,
  useRef,
  useState,
  type FormEvent,
  type PointerEvent as ReactPointerEvent,
} from "react";
import { invoke } from "@tauri-apps/api/core";
import { listen } from "@tauri-apps/api/event";
import {
  DEFAULT_OUTPUT_HEIGHT,
  SPLITTER_HEIGHT,
  STATUS_BAR_HEIGHT,
  TOP_BAR_HEIGHT,
  clampOutputHeight,
  computeDualPaneLayout,
  type PaneRect,
} from "./layout";
import type {
  ActiveBufferState,
  ChromeVisibility,
  CursorStatus,
  HostError,
  HostSnapshot,
  ScitePane,
  TabListState,
} from "./types";

const PRESET_LANGUAGES: Array<{ value: string; label: string }> = [
  { value: "null", label: "Plain Text" },
  { value: "cpp", label: "C++" },
  { value: "python", label: "Python" },
  { value: "rust", label: "Rust" },
  { value: "json", label: "JSON" },
  { value: "markdown", label: "Markdown" },
  { value: "bash", label: "Shell" },
];

const INITIAL_CHROME: ChromeVisibility = {
  showToolbar: true,
  showTabbar: false,
  showStatusbar: true,
  showOutput: false,
  outputSplitVertical: false,
};

function pushPaneRect(pane: "editor" | "output", rect: PaneRect): void {
  void invoke("set_pane_rect", {
    pane,
    rect: {
      x: rect.x,
      y: rect.y,
      width: rect.width,
      height: rect.height,
      viewportW: rect.viewportW,
      viewportH: rect.viewportH,
    },
    visible: rect.visible,
  }).catch(() => {
    // Host reports errors through structured events once attached.
  });
}

function IconNew() {
  return (
    <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <path d="M4 2.25h5.2L12.75 5.8v7.95H4z" />
      <path d="M9 2.25V6h3.75" />
    </svg>
  );
}

function IconOpen() {
  return (
    <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <path d="M2 4.25h4.2l1.3 1.5H14v7H2z" />
    </svg>
  );
}

function IconSave() {
  return (
    <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <path d="M2.75 2.75h8.6l1.9 1.9v8.6H2.75z" />
      <path d="M5.25 2.75v3.5h5v-3.5" />
      <path d="M5 13.25v-3.5h6v3.5" />
    </svg>
  );
}

function IconOutput() {
  return (
    <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <rect x="2.25" y="2.75" width="11.5" height="10.5" rx="1.2" />
      <path d="M2.25 9.25h11.5" />
    </svg>
  );
}

export default function App() {
  const [attached, setAttached] = useState(false);
  const [startupMs, setStartupMs] = useState<number | null>(null);
  const [tabs, setTabs] = useState<TabListState>({ items: [], activeIndex: 0 });
  const [activeBuffer, setActiveBuffer] = useState<ActiveBufferState | null>(null);
  const [cursor, setCursor] = useState<CursorStatus | null>(null);
  const [focusedPane, setFocusedPane] = useState<ScitePane>("none");
  const [chrome, setChrome] = useState<ChromeVisibility>(INITIAL_CHROME);
  const [statusText, setStatusText] = useState("");
  const [lastError, setLastError] = useState("");
  const [pathDraft, setPathDraft] = useState("");
  const [viewport, setViewport] = useState(() => ({
    width: window.innerWidth,
    height: window.innerHeight,
  }));
  const [outputHeight, setOutputHeight] = useState(DEFAULT_OUTPUT_HEIGHT);
  const [draggingSplit, setDraggingSplit] = useState(false);

  const dragStartRef = useRef<{ startY: number; startHeight: number } | null>(null);

  const applySnapshot = useCallback((snap: HostSnapshot) => {
    setAttached(snap.attached);
    setStartupMs(snap.startupMs);
    setTabs(snap.tabs);
    setActiveBuffer(snap.activeBuffer);
    setCursor(snap.cursor);
    setFocusedPane(snap.focusedPane);
    setChrome(snap.chrome);
    setStatusText(snap.statusText);
    setLastError(snap.lastError);
  }, []);

  useEffect(() => {
    let active = true;
    const unsubs: Array<() => void> = [];

    const bind = async () => {
      const listeners = await Promise.all([
        listen<number>("host-ready", (ev) => {
          setAttached(true);
          setStartupMs(ev.payload);
          setLastError("");
        }),
        listen<TabListState>("scite-tab-list", (ev) => {
          setTabs(ev.payload);
        }),
        listen<ActiveBufferState>("scite-active-buffer", (ev) => {
          setActiveBuffer(ev.payload);
          setLastError("");
        }),
        listen<{ index: number; dirty: boolean }>("scite-dirty-changed", (ev) => {
          setActiveBuffer((prev) =>
            prev && prev.index === ev.payload.index
              ? { ...prev, dirty: ev.payload.dirty }
              : prev
          );
          setTabs((prev) => ({
            ...prev,
            items: prev.items.map((item) =>
              item.index === ev.payload.index
                ? { ...item, dirty: ev.payload.dirty }
                : item
            ),
          }));
        }),
        listen<string>("scite-status-text", (ev) => {
          setStatusText(ev.payload);
        }),
        listen<CursorStatus>("scite-cursor-status", (ev) => {
          setCursor(ev.payload);
        }),
        listen<ScitePane>("scite-focus-changed", (ev) => {
          setFocusedPane(ev.payload);
        }),
        listen<ChromeVisibility>("scite-chrome-visibility", (ev) => {
          setChrome(ev.payload);
        }),
        listen<HostError>("scite-error", (ev) => {
          setLastError(ev.payload.message);
        }),
      ]);

      if (!active) {
        listeners.forEach((fn) => fn());
        return;
      }
      unsubs.push(...listeners);

      const snapshot = await invoke<HostSnapshot>("get_host_state");
      if (active) {
        applySnapshot(snapshot);
      }
    };

    void bind();
    return () => {
      active = false;
      unsubs.forEach((fn) => fn());
    };
  }, [applySnapshot]);

  useEffect(() => {
    const onResize = () => {
      setViewport({ width: window.innerWidth, height: window.innerHeight });
    };
    window.addEventListener("resize", onResize);
    return () => window.removeEventListener("resize", onResize);
  }, []);

  const layout = useMemo(
    () =>
      computeDualPaneLayout(
        viewport.width,
        viewport.height,
        chrome.showOutput,
        outputHeight,
        TOP_BAR_HEIGHT,
        STATUS_BAR_HEIGHT,
        SPLITTER_HEIGHT
      ),
    [viewport.width, viewport.height, chrome.showOutput, outputHeight]
  );

  useEffect(() => {
    if (!attached) {
      return;
    }
    pushPaneRect("editor", layout.editor);
    pushPaneRect("output", layout.output);
  }, [attached, layout]);

  const handleOpenPathSubmit = (e: FormEvent) => {
    e.preventDefault();
    const trimmed = pathDraft.trim();
    if (!trimmed) {
      return;
    }
    setLastError("");
    void invoke("open_path", { path: trimmed }).catch((err) => {
      setLastError(String(err));
    });
  };

  const handleSave = () => {
    setLastError("");
    const cmd = activeBuffer?.filePath ? "save" : "save_dialog";
    void invoke(cmd).catch((err) => {
      setLastError(String(err));
    });
  };

  const handleToggleOutput = () => {
    setLastError("");
    void invoke<boolean>("toggle_output")
      .then((showOutput) => {
        setChrome((prev) => ({ ...prev, showOutput }));
      })
      .catch((err) => {
        setLastError(String(err));
      });
  };

  const handleSplitterPointerDown = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!chrome.showOutput) {
      return;
    }
    e.preventDefault();
    e.currentTarget.setPointerCapture(e.pointerId);
    dragStartRef.current = { startY: e.clientY, startHeight: layout.outputHeight };
    setDraggingSplit(true);
  };

  const handleSplitterPointerMove = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!dragStartRef.current) {
      return;
    }
    const deltaY = dragStartRef.current.startY - e.clientY;
    setOutputHeight(
      clampOutputHeight(dragStartRef.current.startHeight + deltaY, viewport.height)
    );
  };

  const handleSplitterPointerUp = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!dragStartRef.current) {
      return;
    }
    if (e.currentTarget.hasPointerCapture(e.pointerId)) {
      e.currentTarget.releasePointerCapture(e.pointerId);
    }
    dragStartRef.current = null;
    setDraggingSplit(false);
  };

  const fileTitle = activeBuffer?.title || "Untitled";
  const isDirty = activeBuffer?.dirty ?? false;
  const languageValue = activeBuffer?.language || "null";
  const tabCount = tabs.items.length;

  const statusMessage =
    lastError ||
    statusText ||
    (startupMs !== null ? `Ready · ${startupMs.toFixed(0)} ms` : "Attaching…");
  const statusTone = lastError ? "error" : attached ? "ok" : "neutral";

  return (
    <div className="app-shell">
      <header className="top-bar" role="toolbar" aria-label="Editor controls">
        <div className="toolbar-group">
          <button
            type="button"
            className="toolbar-btn"
            onClick={() => void invoke("new_buffer").catch((err) => setLastError(String(err)))}
            title="New buffer"
          >
            <IconNew />
            <span>New</span>
          </button>
          <button
            type="button"
            className="toolbar-btn"
            onClick={() => void invoke("open_dialog").catch((err) => setLastError(String(err)))}
            title="Open file"
          >
            <IconOpen />
            <span>Open…</span>
          </button>
          <button
            type="button"
            className="toolbar-btn"
            onClick={handleSave}
            title={activeBuffer?.filePath ? "Save file" : "Save file as…"}
          >
            <IconSave />
            <span>Save</span>
          </button>
          <button
            type="button"
            className="toolbar-btn"
            onClick={() => void invoke("save_dialog").catch((err) => setLastError(String(err)))}
            title="Save file as…"
          >
            <span>Save As…</span>
          </button>
        </div>

        <span className="toolbar-divider" aria-hidden="true" />

        <div className="toolbar-group">
          <select
            className="toolbar-select"
            aria-label="Language"
            value={languageValue}
            onChange={(e) =>
              void invoke("set_language", { name: e.target.value }).catch((err) =>
                setLastError(String(err))
              )
            }
          >
            {!PRESET_LANGUAGES.some((lang) => lang.value === languageValue) && (
              <option value={languageValue}>{languageValue}</option>
            )}
            {PRESET_LANGUAGES.map((lang) => (
              <option key={lang.value} value={lang.value}>
                {lang.label}
              </option>
            ))}
          </select>

          <button
            type="button"
            className="toolbar-btn"
            aria-pressed={chrome.showOutput}
            onClick={handleToggleOutput}
            title="Toggle output pane"
          >
            <IconOutput />
            <span>Output</span>
          </button>
        </div>

        <span className="toolbar-divider" aria-hidden="true" />

        <form className="path-form" onSubmit={handleOpenPathSubmit}>
          <input
            type="text"
            className="path-input"
            aria-label="Open file path"
            placeholder="Open path (Enter)…"
            value={pathDraft}
            onChange={(e) => setPathDraft(e.target.value)}
            spellCheck={false}
          />
        </form>

        <div className="buffer-summary" title={activeBuffer?.filePath || "Untitled"}>
          {isDirty && <span className="dirty-badge" aria-label="Unsaved changes" />}
          <span className="buffer-title">{fileTitle}</span>
          {tabCount > 1 && <span>({tabCount})</span>}
        </div>
      </header>

      <main className="workspace" aria-label="Native editor workspace">
        <div
          className="pane-slot"
          style={{
            top: 0,
            height: `${layout.editor.height}px`,
          }}
        >
          {!attached && "Attaching native ScintillaView…"}
        </div>

        {chrome.showOutput && (
          <>
            <div
              role="separator"
              aria-orientation="horizontal"
              aria-label="Resize output pane"
              tabIndex={0}
              className="pane-splitter"
              data-dragging={draggingSplit ? "true" : "false"}
              style={{ top: `${layout.editor.height}px` }}
              onPointerDown={handleSplitterPointerDown}
              onPointerMove={handleSplitterPointerMove}
              onPointerUp={handleSplitterPointerUp}
              onPointerCancel={handleSplitterPointerUp}
              onKeyDown={(e) => {
                if (e.key === "ArrowUp") {
                  e.preventDefault();
                  setOutputHeight((h) => clampOutputHeight(h + 24, viewport.height));
                } else if (e.key === "ArrowDown") {
                  e.preventDefault();
                  setOutputHeight((h) => clampOutputHeight(h - 24, viewport.height));
                }
              }}
            />
            <div
              className="pane-slot"
              style={{
                top: `${layout.editor.height + SPLITTER_HEIGHT}px`,
                height: `${layout.output.height}px`,
              }}
            />
          </>
        )}
      </main>

      <footer className="status-bar" aria-label="Editor status">
        <div className="status-items">
          <span className="status-item">
            {cursor ? `Ln ${cursor.line}, Col ${cursor.column}` : "Ln —, Col —"}
          </span>
          <span className="status-sep" aria-hidden="true" />
          <span className="status-item">
            {activeBuffer ? activeBuffer.language || "Plain" : "—"}
          </span>
          <span className="status-sep" aria-hidden="true" />
          <span className="status-item">{activeBuffer?.eolMode || "LF"}</span>
          <span className="status-sep" aria-hidden="true" />
          <span className="status-item">{activeBuffer?.encoding || "UTF-8"}</span>
          {activeBuffer?.readOnly && (
            <>
              <span className="status-sep" aria-hidden="true" />
              <span className="status-item">RO</span>
            </>
          )}
          <span className="status-sep" aria-hidden="true" />
          <span className="status-item">
            {activeBuffer
              ? `${activeBuffer.lineCount}L · ${activeBuffer.byteLength}B`
              : "0L · 0B"}
          </span>
          {focusedPane !== "none" && (
            <>
              <span className="status-sep" aria-hidden="true" />
              <span className="status-item">
                {focusedPane === "editor" ? "Editor" : "Output"}
              </span>
            </>
          )}
        </div>

        <span className="status-message" data-tone={statusTone} title={statusMessage}>
          {statusMessage}
        </span>
      </footer>
    </div>
  );
}
