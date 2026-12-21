export interface PaneRect {
  x: number;
  y: number;
  width: number;
  height: number;
  viewportW: number;
  viewportH: number;
  visible: boolean;
}

export interface DualPaneLayout {
  editor: PaneRect;
  output: PaneRect;
  outputHeight: number;
}

export const TOP_BAR_HEIGHT = 38;
export const STATUS_BAR_HEIGHT = 24;
export const SPLITTER_HEIGHT = 5;
export const MIN_EDITOR_HEIGHT = 120;
export const MIN_OUTPUT_HEIGHT = 80;
export const DEFAULT_OUTPUT_HEIGHT = 180;

export function clampOutputHeight(
  desired: number,
  viewportH: number,
  topBarH = TOP_BAR_HEIGHT,
  statusBarH = STATUS_BAR_HEIGHT,
  splitterH = SPLITTER_HEIGHT
): number {
  const usable = Math.max(0, viewportH - topBarH - statusBarH - splitterH);
  const maxOutput = Math.max(0, usable - MIN_EDITOR_HEIGHT);
  if (maxOutput < MIN_OUTPUT_HEIGHT) {
    return Math.round(maxOutput);
  }
  return Math.round(Math.min(Math.max(desired, MIN_OUTPUT_HEIGHT), maxOutput));
}

export function computeDualPaneLayout(
  viewportW: number,
  viewportH: number,
  showOutput: boolean,
  desiredOutputHeight: number,
  topBarH = TOP_BAR_HEIGHT,
  statusBarH = STATUS_BAR_HEIGHT,
  splitterH = SPLITTER_HEIGHT
): DualPaneLayout {
  const w = Math.max(0, Math.round(viewportW));
  const h = Math.max(0, Math.round(viewportH));
  const usable = Math.max(0, h - topBarH - statusBarH);

  if (!showOutput) {
    return {
      editor: {
        x: 0,
        y: topBarH,
        width: w,
        height: usable,
        viewportW: w,
        viewportH: h,
        visible: true,
      },
      output: {
        x: 0,
        y: topBarH + usable,
        width: w,
        height: 0,
        viewportW: w,
        viewportH: h,
        visible: false,
      },
      outputHeight: desiredOutputHeight,
    };
  }

  const outH = clampOutputHeight(
    desiredOutputHeight,
    h,
    topBarH,
    statusBarH,
    splitterH
  );
  const edH = Math.max(0, usable - splitterH - outH);

  return {
    editor: {
      x: 0,
      y: topBarH,
      width: w,
      height: edH,
      viewportW: w,
      viewportH: h,
      visible: true,
    },
    output: {
      x: 0,
      y: topBarH + edH + splitterH,
      width: w,
      height: outH,
      viewportW: w,
      viewportH: h,
      visible: outH > 0,
    },
    outputHeight: outH,
  };
}
