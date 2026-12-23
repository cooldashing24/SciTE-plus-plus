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
  DEFAULT_OUTPUT_WIDTH,
  SPLITTER_HEIGHT,
  STATUS_BAR_HEIGHT,
  TOP_BAR_HEIGHT,
  clampOutputHeight,
  clampOutputWidth,
  computeDualPaneLayout,
  type PaneRect,
} from "./layout";
import type {
  ActiveBufferState,
  ChromeVisibility,
  CursorStatus,
  HostError,
  HostSnapshot,
  JobState,
  LanguageEntry,
  ScitePane,
  TabListState,
  UiPrefs,
} from "./types";

const INITIAL_JOB: JobState = {
  running: false,
  commandLabel: "",
};

const LEXER_TO_EXT_ALIAS: Record<string, string> = {
  null: "txt",
  cpp: "c",
  hypertext: "html",
  bash: "sh",
  props: "properties",
  makefile: "mak",
  errorlist: "err",
};

const LEXER_EXT_FAMILIES: Record<string, string[]> = {
  null: ["txt", "text"],
  cpp: [
    "c", "cc", "cpp", "cxx", "h", "hh", "hpp", "hxx",
    "cs", "java", "js", "mjs", "cjs", "jsx", "ts", "tsx",
    "d", "idl", "rc", "vala", "as", "go", "flash",
  ],
  hypertext: ["html", "htm", "xhtml", "php", "asp", "aspx", "jsp"],
  xml: ["xml", "svg", "xsd", "xslt", "plist", "xaml"],
  bash: ["sh", "bash", "zsh", "ksh"],
  props: ["properties", "props", "ini", "cfg", "conf"],
  makefile: ["mak", "makefile", "mk"],
  errorlist: ["err"],
  python: ["py", "pyw", "pyi"],
  rust: ["rs"],
  ruby: ["rb", "rbw"],
  perl: ["pl", "pm"],
  lua: ["lua"],
  sql: ["sql"],
  yaml: ["yaml", "yml"],
  json: ["json"],
  markdown: ["md", "markdown"],
  css: ["css", "scss", "less"],
};

const SAFE_LANGUAGE_VALUE_RE = /^[A-Za-z0-9._+-]{1,64}$/;

function resolveSelectedLanguageExt(
  languages: LanguageEntry[],
  activeBuffer: ActiveBufferState | null
): string {
  if (!activeBuffer) {
    return "txt";
  }
  const langLower = (activeBuffer.language || "").toLowerCase();
  if (!langLower || langLower === "null") {
    const plain = languages.find((l) => l.extension.toLowerCase() === "txt");
    return plain ? plain.extension : "null";
  }

  const path = activeBuffer.filePath;
  if (path) {
    const slash = Math.max(path.lastIndexOf("/"), path.lastIndexOf("\\"));
    const base = slash >= 0 ? path.slice(slash + 1) : path;
    const dot = base.lastIndexOf(".");
    if (dot >= 0 && dot < base.length - 1) {
      const ext = base.slice(dot + 1).toLowerCase();
      const byExt = languages.find((l) => l.extension.toLowerCase() === ext);
      if (byExt) {
        const entryExt = byExt.extension.toLowerCase();
        const family = LEXER_EXT_FAMILIES[langLower];
        const matchesLexer =
          entryExt === langLower ||
          LEXER_TO_EXT_ALIAS[langLower] === entryExt ||
          (family ? family.includes(entryExt) : false);
        if (matchesLexer) {
          return byExt.extension;
        }
      }
    }
  }

  const exact = languages.find(
    (l) =>
      l.extension.toLowerCase() === langLower ||
      l.label.toLowerCase() === langLower
  );
  if (exact) {
    return exact.extension;
  }
  const alias = LEXER_TO_EXT_ALIAS[langLower];
  if (alias) {
    const byAlias = languages.find((l) => l.extension.toLowerCase() === alias);
    if (byAlias) {
      return byAlias.extension;
    }
  }
  return activeBuffer.language || "null";
}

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

function IconSplitVertical() {
  return (
    <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <rect x="2.25" y="2.75" width="11.5" height="10.5" rx="1.2" />
      <path d="M9.5 2.75v10.5" />
    </svg>
  );
}

function IconPlay() {
  return (
    <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <path d="M4.5 3.25v9.5L12.5 8z" />
    </svg>
  );
}

function IconStop() {
  return (
    <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <rect x="4" y="4" width="8" height="8" rx="1" />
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
  const [job, setJob] = useState<JobState>(INITIAL_JOB);
  const [languages, setLanguages] = useState<LanguageEntry[]>([]);
  const [statusText, setStatusText] = useState("");
  const [lastError, setLastError] = useState("");
  const [pathDraft, setPathDraft] = useState("");
  const [viewport, setViewport] = useState(() => ({
    width: window.innerWidth,
    height: window.innerHeight,
  }));
  const [outputHeight, setOutputHeight] = useState(DEFAULT_OUTPUT_HEIGHT);
  const [outputWidth, setOutputWidth] = useState(DEFAULT_OUTPUT_WIDTH);
  const [tabPrefs, setTabPrefs] = useState<{
    tabWidth: number;
    indentSize: number;
    useTabs: boolean;
  }>({ tabWidth: 4, indentSize: 4, useTabs: false });
  const [draggingSplit, setDraggingSplit] = useState(false);

  const dragStartRef = useRef<{
    vertical: boolean;
    startPos: number;
    startSize: number;
  } | null>(null);
  const persistTimerRef = useRef<number | null>(null);

  const persistOutputSize = useCallback(
    (verticalSplit: boolean, sizePx: number, debounced = false) => {
      if (persistTimerRef.current !== null) {
        window.clearTimeout(persistTimerRef.current);
        persistTimerRef.current = null;
      }
      const send = () => {
        if (sizePx >= 40) {
          void invoke("set_output_size", {
            verticalSplit,
            sizePx: Math.round(sizePx),
          }).catch(() => {
            // Host reports errors through structured events.
          });
        }
      };
      if (debounced) {
        persistTimerRef.current = window.setTimeout(() => {
          persistTimerRef.current = null;
          send();
        }, 200);
      } else {
        send();
      }
    },
    []
  );

  const fetchUiPrefs = useCallback(() => {
    void invoke<UiPrefs>("get_ui_prefs")
      .then((prefs) => {
        setTabPrefs({
          tabWidth: prefs.tabWidth,
          indentSize: prefs.indentSize,
          useTabs: prefs.useTabs,
        });
        if (prefs.outputHeight >= 40) {
          setOutputHeight(clampOutputHeight(prefs.outputHeight, window.innerHeight));
        }
        if (prefs.outputWidth >= 40) {
          setOutputWidth(clampOutputWidth(prefs.outputWidth, window.innerWidth));
        }
      })
      .catch((err) => {
        setLastError(String(err));
      });
  }, []);

  const fetchLanguages = useCallback(() => {
    void invoke<LanguageEntry[]>("get_languages")
      .then((list) => {
        setLanguages(list);
      })
      .catch((err) => {
        setLastError(String(err));
      });
  }, []);

  const applySnapshot = useCallback((snap: HostSnapshot) => {
    setAttached(snap.attached);
    setStartupMs(snap.startupMs);
    setTabs(snap.tabs);
    setActiveBuffer(snap.activeBuffer);
    setCursor(snap.cursor);
    setFocusedPane(snap.focusedPane);
    setChrome(snap.chrome);
    setJob(snap.job ?? INITIAL_JOB);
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
          fetchLanguages();
          fetchUiPrefs();
        }),
        listen<TabListState>("scite-tab-list", (ev) => {
          setTabs(ev.payload);
        }),
        listen<ActiveBufferState>("scite-active-buffer", (ev) => {
          setActiveBuffer(ev.payload);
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
        listen<JobState>("scite-job-state", (ev) => {
          setJob(ev.payload);
        }),
        listen<UiPrefs>("scite-ui-prefs-changed", (ev) => {
          setTabPrefs({
            tabWidth: ev.payload.tabWidth,
            indentSize: ev.payload.indentSize,
            useTabs: ev.payload.useTabs,
          });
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
        if (snapshot.attached) {
          fetchLanguages();
          fetchUiPrefs();
        }
      }
    };

    void bind().catch((err) => {
      if (active) {
        setLastError(String(err));
      }
    });
    return () => {
      active = false;
      if (persistTimerRef.current !== null) {
        window.clearTimeout(persistTimerRef.current);
      }
      unsubs.forEach((fn) => fn());
    };
  }, [applySnapshot, fetchLanguages, fetchUiPrefs]);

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
        SPLITTER_HEIGHT,
        chrome.outputSplitVertical,
        outputWidth
      ),
    [
      viewport.width,
      viewport.height,
      chrome.showOutput,
      chrome.outputSplitVertical,
      outputHeight,
      outputWidth,
    ]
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
    void invoke("save").catch((err) => {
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

  const handleToggleSplitVertical = () => {
    setLastError("");
    void invoke<boolean>("toggle_split_vertical")
      .then((outputSplitVertical) => {
        setChrome((prev) => ({ ...prev, outputSplitVertical }));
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
    const vertical = chrome.outputSplitVertical;
    dragStartRef.current = {
      vertical,
      startPos: vertical ? e.clientX : e.clientY,
      startSize: vertical ? layout.outputWidth : layout.outputHeight,
    };
    setDraggingSplit(true);
  };

  const handleSplitterPointerMove = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!dragStartRef.current) {
      return;
    }
    const { vertical, startPos, startSize } = dragStartRef.current;
    if (vertical) {
      const deltaX = startPos - e.clientX;
      setOutputWidth(clampOutputWidth(startSize + deltaX, viewport.width));
    } else {
      const deltaY = startPos - e.clientY;
      setOutputHeight(clampOutputHeight(startSize + deltaY, viewport.height));
    }
  };

  const handleSplitterPointerUp = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!dragStartRef.current) {
      return;
    }
    const { vertical } = dragStartRef.current;
    if (e.currentTarget.hasPointerCapture(e.pointerId)) {
      e.currentTarget.releasePointerCapture(e.pointerId);
    }
    dragStartRef.current = null;
    setDraggingSplit(false);
    persistOutputSize(
      vertical,
      vertical ? layout.outputWidth : layout.outputHeight,
      false
    );
  };

  const fileTitle = activeBuffer?.title || "Untitled";
  const isDirty = activeBuffer?.dirty ?? false;
  const languageValue = useMemo(
    () => resolveSelectedLanguageExt(languages, activeBuffer),
    [languages, activeBuffer]
  );
  const tabCount = tabs.items.length;

  const friendlyError = lastError.replace(/^invalid argument:\s*/i, "");
  const statusMessage =
    friendlyError ||
    (job.running
      ? `Running: ${job.commandLabel || "command"}`
      : statusText ||
        (startupMs !== null ? `Ready · ${startupMs.toFixed(0)} ms` : "Attaching…"));
  const statusTone = lastError
    ? "error"
    : job.running
      ? "running"
      : attached
        ? "ok"
        : "neutral";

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
            disabled={languages.length === 0}
            onChange={(e) =>
              void invoke("set_language", { name: e.target.value }).catch((err) =>
                setLastError(String(err))
              )
            }
          >
            {languages.length === 0 && (
              <option value={languageValue}>Plain Text</option>
            )}
            {languages.length > 0 &&
              !languages.some((lang) => lang.extension === languageValue) && (
                <option value={languageValue}>{languageValue}</option>
              )}
            {languages.map((lang) => {
              const optionValue = lang.extension || lang.label;
              if (!SAFE_LANGUAGE_VALUE_RE.test(optionValue)) {
                return null;
              }
              return (
                <option key={lang.idmId} value={optionValue}>
                  {lang.label}
                </option>
              );
            })}
          </select>

          <button
            type="button"
            className="toolbar-btn"
            aria-pressed={chrome.showOutput}
            onClick={handleToggleOutput}
            title="Toggle output pane (F8)"
          >
            <IconOutput />
            <span>Output</span>
          </button>

          <button
            type="button"
            className="toolbar-btn"
            aria-pressed={chrome.outputSplitVertical}
            disabled={!attached}
            onClick={handleToggleSplitVertical}
            title={
              chrome.outputSplitVertical
                ? "Output on right (click to dock at bottom)"
                : "Output at bottom (click to dock on right)"
            }
          >
            <IconSplitVertical />
            <span>{chrome.outputSplitVertical ? "Right" : "Bottom"}</span>
          </button>

          <button
            type="button"
            className="toolbar-btn"
            disabled={!attached || job.running}
            onClick={() => {
              setLastError("");
              void invoke("compile_and_run").catch((err) =>
                setLastError(String(err))
              );
            }}
            title="Compile & Run (Cmd+R)"
          >
            <IconPlay />
            <span>Run</span>
          </button>

          <button
            type="button"
            className="toolbar-btn"
            disabled={!attached || !job.running}
            onClick={() => {
              setLastError("");
              void invoke("stop_execute").catch((err) =>
                setLastError(String(err))
              );
            }}
            title="Stop Executing (Cmd+.)"
          >
            <IconStop />
            <span>Stop</span>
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
            top: `${layout.editor.y - TOP_BAR_HEIGHT}px`,
            left: `${layout.editor.x}px`,
            width: `${layout.editor.width}px`,
            height: `${layout.editor.height}px`,
          }}
        >
          {!attached && "Attaching native ScintillaView…"}
        </div>

        {chrome.showOutput && (
          <>
            <div
              role="separator"
              aria-orientation={chrome.outputSplitVertical ? "vertical" : "horizontal"}
              aria-label="Resize output pane"
              tabIndex={0}
              className="pane-splitter"
              data-orientation={chrome.outputSplitVertical ? "vertical" : "horizontal"}
              data-dragging={draggingSplit ? "true" : "false"}
              style={
                chrome.outputSplitVertical
                  ? {
                      top: 0,
                      bottom: 0,
                      left: `${layout.editor.width}px`,
                      width: `${SPLITTER_HEIGHT}px`,
                    }
                  : {
                      left: 0,
                      right: 0,
                      top: `${layout.editor.height}px`,
                      height: `${SPLITTER_HEIGHT}px`,
                    }
              }
              onPointerDown={handleSplitterPointerDown}
              onPointerMove={handleSplitterPointerMove}
              onPointerUp={handleSplitterPointerUp}
              onPointerCancel={handleSplitterPointerUp}
              onDoubleClick={() => {
                if (chrome.outputSplitVertical) {
                  setOutputWidth(DEFAULT_OUTPUT_WIDTH);
                  persistOutputSize(true, DEFAULT_OUTPUT_WIDTH, false);
                } else {
                  setOutputHeight(DEFAULT_OUTPUT_HEIGHT);
                  persistOutputSize(false, DEFAULT_OUTPUT_HEIGHT, false);
                }
              }}
              onKeyDown={(e) => {
                if (chrome.outputSplitVertical) {
                  if (e.key === "ArrowLeft") {
                    e.preventDefault();
                    setOutputWidth((w) => {
                      const next = clampOutputWidth(w + 24, viewport.width);
                      persistOutputSize(true, next, true);
                      return next;
                    });
                  } else if (e.key === "ArrowRight") {
                    e.preventDefault();
                    setOutputWidth((w) => {
                      const next = clampOutputWidth(w - 24, viewport.width);
                      persistOutputSize(true, next, true);
                      return next;
                    });
                  }
                } else if (e.key === "ArrowUp") {
                  e.preventDefault();
                  setOutputHeight((h) => {
                    const next = clampOutputHeight(h + 24, viewport.height);
                    persistOutputSize(false, next, true);
                    return next;
                  });
                } else if (e.key === "ArrowDown") {
                  e.preventDefault();
                  setOutputHeight((h) => {
                    const next = clampOutputHeight(h - 24, viewport.height);
                    persistOutputSize(false, next, true);
                    return next;
                  });
                }
              }}
            />
            <div
              className="pane-slot"
              style={{
                top: `${layout.output.y - TOP_BAR_HEIGHT}px`,
                left: `${layout.output.x}px`,
                width: `${layout.output.width}px`,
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
          <button
            type="button"
            className="status-btn"
            disabled={!attached}
            onClick={() => {
              void invoke("open_tabsize_dialog").catch((err) =>
                setLastError(String(err))
              );
            }}
            title="Change Indentation Settings…"
          >
            {tabPrefs.useTabs
              ? `Tabs: ${tabPrefs.tabWidth}`
              : `Spaces: ${tabPrefs.indentSize}`}
          </button>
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
