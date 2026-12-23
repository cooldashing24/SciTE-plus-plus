import { useEffect, useState, type FormEvent } from "react";
import { invoke } from "@tauri-apps/api/core";
import { getCurrentWindow } from "@tauri-apps/api/window";
import type { UiPrefs } from "./types";

const PRESET_WIDTHS = [2, 4, 8];

export default function TabSizeDialog() {
  const [tabWidth, setTabWidth] = useState("4");
  const [indentSize, setIndentSize] = useState("4");
  const [useTabs, setUseTabs] = useState(false);
  const [loading, setLoading] = useState(true);
  const [saving, setSaving] = useState(false);
  const [error, setError] = useState("");

  useEffect(() => {
    let active = true;
    invoke<UiPrefs>("get_ui_prefs")
      .then((prefs) => {
        if (!active) {
          return;
        }
        setTabWidth(String(prefs.tabWidth));
        setIndentSize(String(prefs.indentSize));
        setUseTabs(prefs.useTabs);
        setLoading(false);
      })
      .catch((err) => {
        if (active) {
          setError(String(err));
          setLoading(false);
        }
      });

    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === "Escape") {
        void getCurrentWindow().close();
      }
    };
    window.addEventListener("keydown", onKeyDown);
    return () => {
      active = false;
      window.removeEventListener("keydown", onKeyDown);
    };
  }, []);

  const handlePreset = (size: number) => {
    setTabWidth(String(size));
    setIndentSize(String(size));
    setError("");
  };

  const handleSubmit = (e: FormEvent) => {
    e.preventDefault();
    const tw = Number.parseInt(tabWidth, 10);
    const ind = Number.parseInt(indentSize, 10);
    if (!Number.isInteger(tw) || tw < 1 || tw > 64) {
      setError("Tab width must be a whole number from 1 to 64.");
      return;
    }
    if (!Number.isInteger(ind) || ind < 1 || ind > 64) {
      setError("Indent size must be a whole number from 1 to 64.");
      return;
    }
    setSaving(true);
    setError("");
    void invoke<UiPrefs>("set_indentation", {
      tabWidth: tw,
      indentSize: ind,
      useTabs,
    })
      .then(() => getCurrentWindow().close())
      .catch((err) => {
        setError(String(err));
        setSaving(false);
      });
  };

  return (
    <div className="dialog-shell">
      <form className="dialog-card" onSubmit={handleSubmit}>
        <h1 className="dialog-title">Indentation Settings</h1>

        <div className="dialog-presets" role="group" aria-label="Common widths">
          {PRESET_WIDTHS.map((size) => {
            const active = tabWidth === String(size) && indentSize === String(size);
            return (
              <button
                key={size}
                type="button"
                className="dialog-preset-btn"
                aria-pressed={active}
                disabled={loading || saving}
                onClick={() => handlePreset(size)}
              >
                {size} spaces
              </button>
            );
          })}
        </div>

        <label className="dialog-field">
          <span>Tab width</span>
          <input
            type="number"
            min={1}
            max={64}
            step={1}
            className="dialog-input"
            value={tabWidth}
            disabled={loading || saving}
            onChange={(e) => {
              setTabWidth(e.target.value);
              setError("");
            }}
          />
        </label>

        <label className="dialog-field">
          <span>Indent size</span>
          <input
            type="number"
            min={1}
            max={64}
            step={1}
            className="dialog-input"
            value={indentSize}
            disabled={loading || saving}
            onChange={(e) => {
              setIndentSize(e.target.value);
              setError("");
            }}
          />
        </label>

        <label className="dialog-checkbox">
          <input
            type="checkbox"
            checked={useTabs}
            disabled={loading || saving}
            onChange={(e) => setUseTabs(e.target.checked)}
          />
          <span>Use tab characters instead of spaces</span>
        </label>

        {error && (
          <p className="dialog-error" role="alert">
            {error}
          </p>
        )}

        <div className="dialog-actions">
          <button
            type="button"
            className="dialog-btn"
            disabled={saving}
            onClick={() => void getCurrentWindow().close()}
          >
            Cancel
          </button>
          <button
            type="submit"
            className="dialog-btn dialog-btn-primary"
            disabled={loading || saving}
          >
            Apply
          </button>
        </div>
      </form>
    </div>
  );
}
