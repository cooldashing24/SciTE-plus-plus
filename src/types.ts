export type ScitePane = "none" | "editor" | "output";

export interface TabInfo {
  index: number;
  title: string;
  filePath: string;
  dirty: boolean;
  readOnly: boolean;
}

export interface TabListState {
  items: TabInfo[];
  activeIndex: number;
}

export interface ActiveBufferState {
  index: number;
  filePath: string;
  title: string;
  language: string;
  encoding: string;
  eolMode: string;
  readOnly: boolean;
  dirty: boolean;
  overwriteMode: boolean;
  lineCount: number;
  byteLength: number;
}

export interface CursorStatus {
  line: number;
  column: number;
  selChars: number;
  selLines: number;
}

export interface ChromeVisibility {
  showToolbar: boolean;
  showTabbar: boolean;
  showStatusbar: boolean;
  showOutput: boolean;
  outputSplitVertical: boolean;
}

export interface HostError {
  code: number;
  message: string;
}

export interface JobState {
  running: boolean;
  commandLabel: string;
}

export interface LanguageEntry {
  menuIndex: number;
  idmId: number;
  label: string;
  extension: string;
}

export interface UiPrefs {
  tabWidth: number;
  indentSize: number;
  useTabs: boolean;
  splitVertical: boolean;
  showOutput: boolean;
  outputHeight: number;
  outputWidth: number;
}

export interface HostSnapshot {
  attached: boolean;
  startupMs: number | null;
  tabs: TabListState;
  activeBuffer: ActiveBufferState | null;
  cursor: CursorStatus | null;
  focusedPane: ScitePane;
  chrome: ChromeVisibility;
  job: JobState;
  statusText: string;
  lastError: string;
}
