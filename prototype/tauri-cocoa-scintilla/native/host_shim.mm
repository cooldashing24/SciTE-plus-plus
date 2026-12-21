#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import "Scintilla.h"
#import "ILexer.h"
#import "ScintillaView.h"
#import "Lexilla.h"
#import "SciLexer.h"
#include "host_shim.h"

#include <cstring>
#include <string>

static inline sptr_t bgr(uint8_t r, uint8_t g, uint8_t b) {
  return (sptr_t)((b << 16) | (g << 8) | r);
}

static const char *kSampleCpp =
    "// PROTOTYPE: Native Cocoa Scintilla 5.7.0 + Lexilla 5.6.0 inside Tauri 2\n"
    "// Zero keystroke/buffer IPC: Scintilla owns this buffer directly.\n"
    "\n"
    "#include <iostream>\n"
    "#include <vector>\n"
    "#include <string>\n"
    "\n"
    "namespace scite_prototype {\n"
    "\n"
    "struct Metrics {\n"
    "  double startup_ms = 0.0;\n"
    "  size_t bytes = 0;\n"
    "};\n"
    "\n"
    "int compute_score(const std::vector<int> &values) {\n"
    "  int total = 0;\n"
    "  for (int v : values) {\n"
    "    if (v > 0) {\n"
    "      total += v * 2;\n"
    "    } else {\n"
    "      total -= 1;\n"
    "    }\n"
    "  }\n"
    "  return total;\n"
    "}\n"
    "\n"
    "void print_banner(const std::string &label) {\n"
    "  std::cout << \"[\" << label << \"] Simple. Fast. Free.\" << std::endl;\n"
    "}\n"
    "\n"
    "} // namespace scite_prototype\n"
    "\n"
    "/*\n"
    " * Try:\n"
    " *  - Typing, selecting, undo/redo, Cmd+C / Cmd+V / Cmd+X / Cmd+A / Cmd+Z\n"
    " *  - Clicking the fold boxes in the margin\n"
    " *  - Clicking the React Find input above and pressing Enter or Cmd+V\n"
    " *  - Dragging window edges to test live resize sync\n"
    " *  - Opening/saving a file via native NSOpenPanel / NSSavePanel sheets\n"
    " */\n"
    "int main() {\n"
    "  std::vector<int> items = {1, 2, 3, -4, 5, 8, 13, 21};\n"
    "  scite_prototype::print_banner(\"SciTE CE\");\n"
    "  std::cout << \"Score: \" << scite_prototype::compute_score(items) << \"\\n\";\n"
    "  return 0;\n"
    "}\n";

@interface PrototypeScintillaBridge : NSObject <ScintillaNotificationProtocol>
@property(nonatomic, weak) NSWindow *window;
@property(nonatomic, weak) NSView *contentView;
@property(nonatomic, weak) NSView *webView;
@property(nonatomic, strong) ScintillaView *scintillaView;
@property(nonatomic, assign) HostStateCallback callback;
@property(nonatomic, assign) void *userData;

@property(nonatomic, assign) NSEdgeInsets insets;
@property(nonatomic, assign) BOOL hasRect;
@property(nonatomic, assign) BOOL dirty;
@property(nonatomic, assign) BOOL editorFocused;
@property(nonatomic, copy) NSString *currentPath;
@property(nonatomic, copy) NSString *currentLexer;
@property(nonatomic, copy) NSString *lastError;

- (void)applyLayout;
- (void)emitState;
- (void)applyLexer:(NSString *)lexerName;
- (void)configureBaseStyles;
- (void)loadFileAtURL:(NSURL *)url;
- (void)saveFileToURL:(NSURL *)url;
- (void)presentOpenDialog;
- (void)presentSaveDialog;
@end

@implementation PrototypeScintillaBridge

- (instancetype)init {
  if ((self = [super init])) {
    _currentPath = @"";
    _currentLexer = @"cpp";
    _lastError = @"";
  }
  return self;
}

- (void)dealloc {
  [self teardownObservers];
}

- (void)teardownObservers {
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  if (self.window) {
    @try {
      [self.window removeObserver:self forKeyPath:@"firstResponder"];
    } @catch (__unused NSException *e) {
    }
  }
}

- (void)installObservers {
  if (self.contentView) {
    [self.contentView setPostsFrameChangedNotifications:YES];
    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(contentViewFrameDidChange:)
               name:NSViewFrameDidChangeNotification
             object:self.contentView];
  }
  if (self.window) {
    [self.window addObserver:self
                  forKeyPath:@"firstResponder"
                     options:NSKeyValueObservingOptionNew
                     context:nil];
  }
}

- (void)contentViewFrameDidChange:(__unused NSNotification *)note {
  if (![NSThread isMainThread]) return;
  [self applyLayout];
}

- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id> *)change
                       context:(void *)context {
  if (object == self.window && [keyPath isEqualToString:@"firstResponder"]) {
    NSResponder *fr = change[NSKeyValueChangeNewKey];
    BOOL isEditor = NO;
    if ([fr isKindOfClass:[NSView class]] && self.scintillaView != nil) {
      NSView *v = (NSView *)fr;
      isEditor = (v == self.scintillaView || [v isDescendantOf:self.scintillaView]);
    }
    if (isEditor != self.editorFocused) {
      self.editorFocused = isEditor;
      [self emitState];
    }
    return;
  }
  [super observeValueForKeyPath:keyPath ofObject:object change:change context:context];
}

- (void)applyLayout {
  if (!self.hasRect || !self.contentView || !self.scintillaView) return;
  NSRect bounds = self.contentView.bounds;
  CGFloat w = MAX(0.0, bounds.size.width - self.insets.left - self.insets.right);
  CGFloat h = MAX(0.0, bounds.size.height - self.insets.top - self.insets.bottom);
  CGFloat x = self.insets.left;
  CGFloat y = [self.contentView isFlipped]
                  ? self.insets.top
                  : (bounds.size.height - self.insets.top - h);
  NSRect target = NSMakeRect(round(x), round(y), round(w), round(h));

  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  [self.scintillaView setFrame:target];
  [CATransaction commit];
}

- (void)emitState {
  if (!self.callback || !self.scintillaView) return;
  NSRect frame = self.scintillaView.frame;
  HostStateEvent ev = {};
  std::string pathStr = self.currentPath ? self.currentPath.UTF8String : "";
  std::string lexStr = self.currentLexer ? self.currentLexer.UTF8String : "null";
  std::string errStr = self.lastError ? self.lastError.UTF8String : "";
  ev.file_path = pathStr.c_str();
  ev.lexer_name = lexStr.c_str();
  ev.dirty = self.dirty;
  ev.editor_focused = self.editorFocused;
  ev.byte_length = [self.scintillaView message:SCI_GETLENGTH];
  ev.line_count = [self.scintillaView message:SCI_GETLINECOUNT];
  ev.appkit_x = frame.origin.x;
  ev.appkit_y = frame.origin.y;
  ev.appkit_w = frame.size.width;
  ev.appkit_h = frame.size.height;
  ev.content_flipped = self.contentView ? [self.contentView isFlipped] : false;
  ev.last_error = errStr.c_str();
  self.callback(&ev, self.userData);
}

- (void)configureBaseStyles {
  ScintillaView *sv = self.scintillaView;
  [sv message:SCI_SETCODEPAGE wParam:SC_CP_UTF8];
  [sv message:SCI_SETUSETABS wParam:0];
  [sv message:SCI_SETTABWIDTH wParam:2];
  [sv message:SCI_SETINDENT wParam:2];
  [sv message:SCI_SETEOLMODE wParam:SC_EOL_LF];
  [sv message:SCI_SETMULTIPLESELECTION wParam:1];
  [sv message:SCI_SETADDITIONALSELECTIONTYPING wParam:1];
  [sv message:SCI_SETMULTIPASTE wParam:SC_MULTIPASTE_EACH];
  [sv message:SCI_SETUNDOCOLLECTION wParam:1];
  [sv message:SCI_SETBUFFEREDDRAW wParam:1];
  [sv message:SCI_SETSCROLLWIDTHTRACKING wParam:1];

  // Default font & colors (Classic light SciTE-inspired palette)
  [sv message:SCI_STYLESETFONT wParam:STYLE_DEFAULT lParam:(sptr_t)"Menlo"];
  [sv message:SCI_STYLESETSIZE wParam:STYLE_DEFAULT lParam:13];
  [sv message:SCI_STYLESETFORE wParam:STYLE_DEFAULT lParam:bgr(0x1e, 0x20, 0x24)];
  [sv message:SCI_STYLESETBACK wParam:STYLE_DEFAULT lParam:bgr(0xff, 0xff, 0xff)];
  [sv message:SCI_STYLECLEARALL];

  [sv message:SCI_SETCARETLINEVISIBLE wParam:1];
  [sv message:SCI_SETELEMENTCOLOUR wParam:SC_ELEMENT_CARET_LINE_BACK lParam:(sptr_t)0x18D8D8D8];
  [sv message:SCI_SETELEMENTCOLOUR wParam:SC_ELEMENT_SELECTION_BACK lParam:(sptr_t)0xFFCFE4FF];

  // Line number margin (0)
  [sv message:SCI_SETMARGINTYPEN wParam:0 lParam:SC_MARGIN_NUMBER];
  [sv message:SCI_SETMARGINWIDTHN wParam:0 lParam:48];
  [sv message:SCI_STYLESETFORE wParam:STYLE_LINENUMBER lParam:bgr(0x6b, 0x72, 0x80)];
  [sv message:SCI_STYLESETBACK wParam:STYLE_LINENUMBER lParam:bgr(0xf3, 0xf4, 0xf6)];

  // Small padding margin (1)
  [sv message:SCI_SETMARGINWIDTHN wParam:1 lParam:6];

  // Fold margin (2)
  [sv message:SCI_SETMARGINTYPEN wParam:2 lParam:SC_MARGIN_SYMBOL];
  [sv message:SCI_SETMARGINMASKN wParam:2 lParam:SC_MASK_FOLDERS];
  [sv message:SCI_SETMARGINSENSITIVEN wParam:2 lParam:1];
  [sv message:SCI_SETMARGINWIDTHN wParam:2 lParam:16];
  [sv message:SCI_SETFOLDMARGINCOLOUR wParam:1 lParam:bgr(0xf8, 0xf9, 0xfa)];
  [sv message:SCI_SETFOLDMARGINHICOLOUR wParam:1 lParam:bgr(0xf8, 0xf9, 0xfa)];
  [sv message:SCI_SETFOLDFLAGS wParam:SC_FOLDFLAG_LINEAFTER_CONTRACTED];
  [sv message:SCI_SETAUTOMATICFOLD wParam:(SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_CHANGE)];

  sptr_t fg = bgr(0xff, 0xff, 0xff);
  sptr_t bg = bgr(0x6b, 0x72, 0x80);
  int markers[] = {
      SC_MARKNUM_FOLDEROPEN,    SC_MARKNUM_FOLDER,        SC_MARKNUM_FOLDERSUB,
      SC_MARKNUM_FOLDERTAIL,    SC_MARKNUM_FOLDEREND,     SC_MARKNUM_FOLDEROPENMID,
      SC_MARKNUM_FOLDERMIDTAIL,
  };
  int shapes[] = {
      SC_MARK_BOXMINUS,          SC_MARK_BOXPLUS,          SC_MARK_VLINE,
      SC_MARK_LCORNER,           SC_MARK_BOXPLUSCONNECTED, SC_MARK_BOXMINUSCONNECTED,
      SC_MARK_TCORNER,
  };
  for (int i = 0; i < 7; ++i) {
    [sv message:SCI_MARKERDEFINE wParam:markers[i] lParam:shapes[i]];
    [sv message:SCI_MARKERSETFORE wParam:markers[i] lParam:fg];
    [sv message:SCI_MARKERSETBACK wParam:markers[i] lParam:bg];
  }
}

- (void)applyLexer:(NSString *)lexerName {
  ScintillaView *sv = self.scintillaView;
  if (!sv) return;
  NSString *name = lexerName.length > 0 ? lexerName : @"null";
  self.currentLexer = name;

  [self configureBaseStyles];

  if ([name isEqualToString:@"null"] || [name isEqualToString:@"plain"]) {
    [sv message:SCI_SETILEXER wParam:0 lParam:0];
    [sv message:SCI_COLOURISE wParam:0 lParam:-1];
    [self emitState];
    return;
  }

  Scintilla::ILexer5 *lexer = CreateLexer(name.UTF8String);
  if (!lexer) {
    self.lastError = [NSString stringWithFormat:@"Unknown lexer: %@", name];
    [sv message:SCI_SETILEXER wParam:0 lParam:0];
    [self emitState];
    return;
  }
  self.lastError = @"";
  [sv message:SCI_SETILEXER wParam:0 lParam:(sptr_t)lexer];
  [sv message:SCI_SETPROPERTY wParam:(uptr_t)"fold" lParam:(sptr_t)"1"];
  [sv message:SCI_SETPROPERTY wParam:(uptr_t)"fold.compact" lParam:(sptr_t)"0"];
  [sv message:SCI_SETPROPERTY wParam:(uptr_t)"fold.comment" lParam:(sptr_t)"1"];
  [sv message:SCI_SETPROPERTY wParam:(uptr_t)"fold.preprocessor" lParam:(sptr_t)"1"];

  if ([name isEqualToString:@"cpp"]) {
    const char *kw =
        "alignas alignof auto bool break case catch char class const constexpr continue "
        "default delete do double else enum explicit extern false float for friend goto "
        "if inline int long namespace new noexcept nullptr operator override private "
        "protected public return short signed sizeof static struct switch template this "
        "throw true try typedef typename unsigned using virtual void volatile while size_t std vector string";
    [sv message:SCI_SETKEYWORDS wParam:0 lParam:(sptr_t)kw];
    [sv message:SCI_STYLESETFORE wParam:SCE_C_COMMENT lParam:bgr(0x00, 0x7f, 0x00)];
    [sv message:SCI_STYLESETFORE wParam:SCE_C_COMMENTLINE lParam:bgr(0x00, 0x7f, 0x00)];
    [sv message:SCI_STYLESETFORE wParam:SCE_C_COMMENTDOC lParam:bgr(0x3f, 0x70, 0x3f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_C_NUMBER lParam:bgr(0x00, 0x7f, 0x7f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_C_WORD lParam:bgr(0x00, 0x00, 0x7f)];
    [sv message:SCI_STYLESETBOLD wParam:SCE_C_WORD lParam:1];
    [sv message:SCI_STYLESETFORE wParam:SCE_C_STRING lParam:bgr(0x7f, 0x00, 0x7f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_C_CHARACTER lParam:bgr(0x7f, 0x00, 0x7f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_C_PREPROCESSOR lParam:bgr(0x7f, 0x7f, 0x00)];
    [sv message:SCI_STYLESETFORE wParam:SCE_C_OPERATOR lParam:bgr(0x00, 0x00, 0x00)];
    [sv message:SCI_STYLESETBOLD wParam:SCE_C_OPERATOR lParam:1];
  } else if ([name isEqualToString:@"python"]) {
    const char *kw =
        "False None True and as assert async await break class continue def del elif else "
        "except finally for from global if import in is lambda nonlocal not or pass raise "
        "return try while with yield";
    [sv message:SCI_SETKEYWORDS wParam:0 lParam:(sptr_t)kw];
    [sv message:SCI_STYLESETFORE wParam:SCE_P_COMMENTLINE lParam:bgr(0x00, 0x7f, 0x00)];
    [sv message:SCI_STYLESETFORE wParam:SCE_P_NUMBER lParam:bgr(0x00, 0x7f, 0x7f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_P_STRING lParam:bgr(0x7f, 0x00, 0x7f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_P_CHARACTER lParam:bgr(0x7f, 0x00, 0x7f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_P_WORD lParam:bgr(0x00, 0x00, 0x7f)];
    [sv message:SCI_STYLESETBOLD wParam:SCE_P_WORD lParam:1];
    [sv message:SCI_STYLESETFORE wParam:SCE_P_DEFNAME lParam:bgr(0x00, 0x7f, 0x7f)];
    [sv message:SCI_STYLESETBOLD wParam:SCE_P_DEFNAME lParam:1];
    [sv message:SCI_STYLESETFORE wParam:SCE_P_CLASSNAME lParam:bgr(0x00, 0x00, 0xff)];
    [sv message:SCI_STYLESETBOLD wParam:SCE_P_CLASSNAME lParam:1];
  } else if ([name isEqualToString:@"rust"]) {
    const char *kw =
        "as async await break const continue crate dyn else enum extern false fn for if impl "
        "in let loop match mod move mut pub ref return self Self static struct super trait "
        "true type unsafe use where while";
    [sv message:SCI_SETKEYWORDS wParam:0 lParam:(sptr_t)kw];
    [sv message:SCI_STYLESETFORE wParam:SCE_RUST_COMMENTBLOCK lParam:bgr(0x00, 0x7f, 0x00)];
    [sv message:SCI_STYLESETFORE wParam:SCE_RUST_COMMENTLINE lParam:bgr(0x00, 0x7f, 0x00)];
    [sv message:SCI_STYLESETFORE wParam:SCE_RUST_NUMBER lParam:bgr(0x00, 0x7f, 0x7f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_RUST_WORD lParam:bgr(0x00, 0x00, 0x7f)];
    [sv message:SCI_STYLESETBOLD wParam:SCE_RUST_WORD lParam:1];
    [sv message:SCI_STYLESETFORE wParam:SCE_RUST_STRING lParam:bgr(0x7f, 0x00, 0x7f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_RUST_CHARACTER lParam:bgr(0x7f, 0x00, 0x7f)];
    [sv message:SCI_STYLESETFORE wParam:SCE_RUST_MACRO lParam:bgr(0x7f, 0x7f, 0x00)];
  }

  [sv message:SCI_COLOURISE wParam:0 lParam:-1];
  [self emitState];
}

- (NSString *)lexerForURL:(NSURL *)url {
  NSString *ext = url.pathExtension.lowercaseString;
  if ([ext isEqualToString:@"py"]) return @"python";
  if ([ext isEqualToString:@"rs"]) return @"rust";
  if ([@[@"c", @"cc", @"cpp", @"cxx", @"h", @"hh", @"hpp", @"m", @"mm", @"js", @"ts", @"tsx", @"jsx"] containsObject:ext]) {
    return @"cpp";
  }
  return @"null";
}

- (void)loadFileAtURL:(NSURL *)url {
  NSError *error = nil;
  NSData *data = [NSData dataWithContentsOfURL:url options:0 error:&error];
  if (!data) {
    self.lastError = error.localizedDescription ?: @"Failed to read file";
    [self emitState];
    return;
  }
  self.lastError = @"";
  ScintillaView *sv = self.scintillaView;
  [sv message:SCI_CLEARALL];
  if (data.length > 0) {
    [sv message:SCI_ADDTEXT wParam:data.length lParam:(sptr_t)data.bytes];
  }
  [sv message:SCI_EMPTYUNDOBUFFER];
  [sv message:SCI_SETSAVEPOINT];
  [sv message:SCI_GOTOPOS wParam:0];
  self.dirty = NO;
  self.currentPath = url.path;
  [self applyLexer:[self lexerForURL:url]];
  if (self.window) {
    [self.window makeFirstResponder:[sv content]];
  }
}

- (void)saveFileToURL:(NSURL *)url {
  ScintillaView *sv = self.scintillaView;
  sptr_t len = [sv message:SCI_GETLENGTH];
  std::string buf;
  buf.resize((size_t)len);
  if (len > 0) {
    struct Sci_TextRangeFull tr = {};
    tr.chrg.cpMin = 0;
    tr.chrg.cpMax = len;
    tr.lpstrText = buf.data();
    [sv message:SCI_GETTEXTRANGEFULL wParam:0 lParam:(sptr_t)&tr];
  }
  NSData *data = [NSData dataWithBytes:buf.data() length:(NSUInteger)len];
  NSError *error = nil;
  if (![data writeToURL:url options:NSDataWritingAtomic error:&error]) {
    self.lastError = error.localizedDescription ?: @"Failed to save file";
    [self emitState];
    return;
  }
  self.lastError = @"";
  self.currentPath = url.path;
  [sv message:SCI_SETSAVEPOINT];
  self.dirty = NO;
  [self emitState];
}

- (void)presentOpenDialog {
  if (!self.window) return;
  NSOpenPanel *panel = [NSOpenPanel openPanel];
  panel.canChooseFiles = YES;
  panel.canChooseDirectories = NO;
  panel.allowsMultipleSelection = NO;
  [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse result) {
    if (result == NSModalResponseOK && panel.URL) {
      [self loadFileAtURL:panel.URL];
    } else if (self.window && self.scintillaView) {
      [self.window makeFirstResponder:[self.scintillaView content]];
    }
  }];
}

- (void)presentSaveDialog {
  if (!self.window) return;
  NSSavePanel *panel = [NSSavePanel savePanel];
  if (self.currentPath.length > 0) {
    panel.directoryURL = [NSURL fileURLWithPath:[self.currentPath stringByDeletingLastPathComponent]];
    panel.nameFieldStringValue = [self.currentPath lastPathComponent];
  } else {
    panel.nameFieldStringValue = @"untitled.cpp";
  }
  [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse result) {
    if (result == NSModalResponseOK && panel.URL) {
      [self saveFileToURL:panel.URL];
    }
    if (self.window && self.scintillaView) {
      [self.window makeFirstResponder:[self.scintillaView content]];
    }
  }];
}

// ScintillaNotificationProtocol — deliberately NO IPC on SCN_CHARADDED / SCN_UPDATEUI!
- (void)notification:(SCNotification *)notification {
  if (!notification) return;
  switch (notification->nmhdr.code) {
    case SCN_SAVEPOINTLEFT:
      if (!self.dirty) {
        self.dirty = YES;
        [self emitState];
      }
      break;
    case SCN_SAVEPOINTREACHED:
      if (self.dirty) {
        self.dirty = NO;
        [self emitState];
      }
      break;
    default:
      break;
  }
}

@end

static PrototypeScintillaBridge *gBridge = nil;

extern "C" bool host_attach(void *ns_window, void *wk_webview, HostStateCallback cb, void *user_data) {
  if (![NSThread isMainThread]) {
    NSLog(@"[host_shim] ERROR: host_attach called off main thread");
    return false;
  }
  if (!ns_window) return false;
  if (gBridge) host_detach();

  NSWindow *window = (__bridge NSWindow *)ns_window;
  NSView *contentView = [window contentView];
  NSView *webView = wk_webview ? (__bridge NSView *)wk_webview : nil;
  if (!contentView) return false;

  ScintillaView *sv = [[ScintillaView alloc] initWithFrame:NSMakeRect(0, 44, contentView.bounds.size.width, MAX(0, contentView.bounds.size.height - 44))];
  sv.clipsToBounds = YES; // macOS 14+ SDK defaults NSView.clipsToBounds to NO

  PrototypeScintillaBridge *bridge = [[PrototypeScintillaBridge alloc] init];
  bridge.window = window;
  bridge.contentView = contentView;
  bridge.webView = webView;
  bridge.scintillaView = sv;
  bridge.callback = cb;
  bridge.userData = user_data;
  sv.delegate = bridge;

  if (webView && webView.superview == contentView) {
    [contentView addSubview:sv positioned:NSWindowAbove relativeTo:webView];
  } else {
    [contentView addSubview:sv];
  }

  [bridge installObservers];
  [bridge configureBaseStyles];
  [sv message:SCI_ADDTEXT wParam:(uptr_t)std::strlen(kSampleCpp) lParam:(sptr_t)kSampleCpp];
  [sv message:SCI_EMPTYUNDOBUFFER];
  [sv message:SCI_SETSAVEPOINT];
  [bridge applyLexer:@"cpp"];

  gBridge = bridge;
  return true;
}

extern "C" void host_detach(void) {
  if (!gBridge) return;
  [gBridge teardownObservers];
  if (gBridge.scintillaView) {
    gBridge.scintillaView.delegate = nil;
    [gBridge.scintillaView removeFromSuperview];
  }
  gBridge = nil;
}

extern "C" void host_set_container_rect(double x, double y, double width, double height,
                                        double viewport_w, double viewport_h) {
  if (![NSThread isMainThread] || !gBridge) return;
  double left = MAX(0.0, x);
  double top = MAX(0.0, y);
  double right = MAX(0.0, viewport_w - (x + width));
  double bottom = MAX(0.0, viewport_h - (y + height));
  gBridge.insets = NSEdgeInsetsMake(top, left, bottom, right);
  gBridge.hasRect = YES;
  [gBridge applyLayout];
  [gBridge emitState];
}

extern "C" void host_set_lexer(const char *lexer_name) {
  if (![NSThread isMainThread] || !gBridge) return;
  NSString *name = lexer_name ? [NSString stringWithUTF8String:lexer_name] : @"null";
  [gBridge applyLexer:name];
}

extern "C" void host_focus_editor(void) {
  if (![NSThread isMainThread] || !gBridge || !gBridge.window || !gBridge.scintillaView) return;
  [gBridge.window makeFirstResponder:[gBridge.scintillaView content]];
}

extern "C" void host_find_next(const char *query) {
  if (![NSThread isMainThread] || !gBridge || !gBridge.scintillaView || !query || query[0] == '\0') return;
  ScintillaView *sv = gBridge.scintillaView;
  sptr_t len = [sv message:SCI_GETLENGTH];
  sptr_t start = [sv message:SCI_GETSELECTIONEND];
  struct Sci_TextToFindFull ttf = {};
  ttf.chrg.cpMin = start;
  ttf.chrg.cpMax = len;
  ttf.lpstrText = query;
  sptr_t found = [sv message:SCI_FINDTEXTFULL wParam:0 lParam:(sptr_t)&ttf];
  if (found < 0 && start > 0) {
    ttf.chrg.cpMin = 0;
    ttf.chrg.cpMax = start;
    found = [sv message:SCI_FINDTEXTFULL wParam:0 lParam:(sptr_t)&ttf];
  }
  if (found >= 0) {
    [sv message:SCI_SETSEL wParam:(uptr_t)ttf.chrgText.cpMin lParam:ttf.chrgText.cpMax];
    [sv message:SCI_SCROLLCARET];
  }
  [gBridge.window makeFirstResponder:[sv content]];
}

extern "C" void host_open_dialog(void) {
  if (![NSThread isMainThread] || !gBridge) return;
  [gBridge presentOpenDialog];
}

extern "C" void host_save_dialog(void) {
  if (![NSThread isMainThread] || !gBridge) return;
  [gBridge presentSaveDialog];
}

extern "C" void host_save_current(void) {
  if (![NSThread isMainThread] || !gBridge) return;
  if (gBridge.currentPath.length > 0) {
    [gBridge saveFileToURL:[NSURL fileURLWithPath:gBridge.currentPath]];
  } else {
    [gBridge presentSaveDialog];
  }
}
