//! Pane rect validation and parsing for `set_pane_rect` / `focus_pane`.

use crate::ffi::{ScitePane, SciteRect};
use serde::Deserialize;

#[derive(Debug, Clone, Copy, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PaneRect {
    pub x: f64,
    pub y: f64,
    pub width: f64,
    pub height: f64,
    pub viewport_w: f64,
    pub viewport_h: f64,
}

pub fn parse_pane(name: &str) -> Result<ScitePane, String> {
    match name {
        "editor" => Ok(ScitePane::Editor),
        "output" => Ok(ScitePane::Output),
        other => Err(format!("invalid pane '{other}' (expected 'editor' or 'output')")),
    }
}

pub fn build_scite_rect(
    x: f64,
    y: f64,
    width: f64,
    height: f64,
    viewport_w: f64,
    viewport_h: f64,
) -> Result<SciteRect, String> {
    const MAX_COORD: f64 = 65536.0;
    for (label, val) in [
        ("x", x),
        ("y", y),
        ("width", width),
        ("height", height),
        ("viewport_w", viewport_w),
        ("viewport_h", viewport_h),
    ] {
        if !val.is_finite() {
            return Err(format!("pane rect field '{label}' must be finite"));
        }
        if val.abs() > MAX_COORD {
            return Err(format!(
                "pane rect field '{label}' exceeds maximum allowed bound ({MAX_COORD})"
            ));
        }
    }
    if width < 0.0 || height < 0.0 || viewport_w < 0.0 || viewport_h < 0.0 {
        return Err("pane rect dimensions must be non-negative".to_string());
    }
    Ok(SciteRect {
        x: x.max(0.0),
        y: y.max(0.0),
        width,
        height,
        viewport_w,
        viewport_h,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_valid_panes_and_rejects_unknown() {
        assert_eq!(parse_pane("editor").unwrap(), ScitePane::Editor);
        assert_eq!(parse_pane("output").unwrap(), ScitePane::Output);
        assert!(parse_pane("none").is_err());
        assert!(parse_pane("sidebar").is_err());
    }

    #[test]
    fn validates_and_clamps_pane_rects() {
        let rect = build_scite_rect(-2.0, 38.0, 1024.0, 658.0, 1024.0, 720.0).unwrap();
        assert_eq!(rect.x, 0.0);
        assert_eq!(rect.y, 38.0);
        assert_eq!(rect.width, 1024.0);
        assert_eq!(rect.height, 658.0);

        assert!(build_scite_rect(0.0, 0.0, -1.0, 100.0, 800.0, 600.0).is_err());
        assert!(build_scite_rect(f64::NAN, 0.0, 100.0, 100.0, 800.0, 600.0).is_err());
        assert!(build_scite_rect(0.0, f64::INFINITY, 100.0, 100.0, 800.0, 600.0).is_err());
        assert!(build_scite_rect(0.0, 0.0, 70000.0, 100.0, 800.0, 600.0).is_err());
        assert!(build_scite_rect(-70000.0, 0.0, 100.0, 100.0, 800.0, 600.0).is_err());
    }
}
