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
  outputWidth: number;
  splitVertical: boolean;
}

export const TOP_BAR_HEIGHT = 38;
export const STATUS_BAR_HEIGHT = 24;
export const SPLITTER_HEIGHT = 5;
export const SPLITTER_WIDTH = 5;
export const MIN_EDITOR_HEIGHT = 120;
export const MIN_OUTPUT_HEIGHT = 80;
export const DEFAULT_OUTPUT_HEIGHT = 180;
export const MIN_EDITOR_WIDTH = 280;
export const MIN_OUTPUT_WIDTH = 160;
export const DEFAULT_OUTPUT_WIDTH = 320;
export const MAX_OUTPUT_WIDTH_RATIO = 0.65;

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

export function clampOutputWidth(
  desired: number,
  viewportW: number,
  splitterW = SPLITTER_WIDTH
): number {
  const usable = Math.max(0, viewportW - splitterW);
  const byEditorMin = Math.max(0, usable - MIN_EDITOR_WIDTH);
  const byRatio = Math.round(viewportW * MAX_OUTPUT_WIDTH_RATIO);
  const maxOutput = Math.max(0, Math.min(byEditorMin, byRatio));
  if (maxOutput < MIN_OUTPUT_WIDTH) {
    return Math.round(maxOutput);
  }
  return Math.round(Math.min(Math.max(desired, MIN_OUTPUT_WIDTH), maxOutput));
}

export function computeDualPaneLayout(
  viewportW: number,
  viewportH: number,
  showOutput: boolean,
  desiredOutputHeight: number,
  topBarH = TOP_BAR_HEIGHT,
  statusBarH = STATUS_BAR_HEIGHT,
  splitterSize = SPLITTER_HEIGHT,
  splitVertical = false,
  desiredOutputWidth = DEFAULT_OUTPUT_WIDTH
): DualPaneLayout {
  const w = Math.max(0, Math.round(viewportW));
  const h = Math.max(0, Math.round(viewportH));
  const usableH = Math.max(0, h - topBarH - statusBarH);

  if (!showOutput) {
    return {
      editor: {
        x: 0,
        y: topBarH,
        width: w,
        height: usableH,
        viewportW: w,
        viewportH: h,
        visible: true,
      },
      output: splitVertical
        ? {
            x: w,
            y: topBarH,
            width: 0,
            height: usableH,
            viewportW: w,
            viewportH: h,
            visible: false,
          }
        : {
            x: 0,
            y: topBarH + usableH,
            width: w,
            height: 0,
            viewportW: w,
            viewportH: h,
            visible: false,
          },
      outputHeight: desiredOutputHeight,
      outputWidth: desiredOutputWidth,
      splitVertical,
    };
  }

  if (splitVertical) {
    const outW = clampOutputWidth(desiredOutputWidth, w, splitterSize);
    const edW = Math.max(0, w - splitterSize - outW);

    return {
      editor: {
        x: 0,
        y: topBarH,
        width: edW,
        height: usableH,
        viewportW: w,
        viewportH: h,
        visible: true,
      },
      output: {
        x: edW + splitterSize,
        y: topBarH,
        width: outW,
        height: usableH,
        viewportW: w,
        viewportH: h,
        visible: outW > 0,
      },
      outputHeight: desiredOutputHeight,
      outputWidth: outW,
      splitVertical: true,
    };
  }

  const outH = clampOutputHeight(
    desiredOutputHeight,
    h,
    topBarH,
    statusBarH,
    splitterSize
  );
  const edH = Math.max(0, usableH - splitterSize - outH);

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
      y: topBarH + edH + splitterSize,
      width: w,
      height: outH,
      viewportW: w,
      viewportH: h,
      visible: outH > 0,
    },
    outputHeight: outH,
    outputWidth: desiredOutputWidth,
    splitVertical: false,
  };
}
