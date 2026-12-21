use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

fn copy_matching_files(src_dir: &Path, dst_dir: &Path, exts: &[&str]) {
    fs::create_dir_all(dst_dir).expect("failed to create resource destination directory");
    let entries = fs::read_dir(src_dir).expect("failed to read source resource directory");
    for entry in entries.flatten() {
        let path = entry.path();
        if !path.is_file() {
            continue;
        }
        let Some(ext) = path.extension().and_then(|s| s.to_str()) else {
            continue;
        };
        if exts.contains(&ext) {
            let file_name = path.file_name().expect("resource file name missing");
            let dst = dst_dir.join(file_name);
            fs::copy(&path, &dst).unwrap_or_else(|e| {
                panic!(
                    "failed to copy resource {} -> {}: {e}",
                    path.display(),
                    dst.display()
                )
            });
        }
    }
}

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo_root = manifest_dir
        .parent()
        .expect("src-tauri must live under repo root");
    let native_dir = repo_root.join("native");
    let out_dir = PathBuf::from(env::var("OUT_DIR").unwrap());
    let build_dir = out_dir.join("native-build");
    let bundled_dir = manifest_dir.join("bundled-resources");

    println!("cargo:rerun-if-changed=../native/CMakeLists.txt");
    println!("cargo:rerun-if-changed=../native/common");
    println!("cargo:rerun-if-changed=../native/macos");

    let target_os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    if target_os == "macos" {
        let configure = Command::new("cmake")
            .args([
                "-S",
                native_dir.to_str().expect("non-UTF8 native path"),
                "-B",
                build_dir.to_str().expect("non-UTF8 build path"),
                "-DCMAKE_BUILD_TYPE=Release",
                "-DSCITE_HOST_BACKEND=macos",
                "-DSCITE_BUILD_TESTS=OFF",
            ])
            .status()
            .expect("failed to execute cmake configure");
        assert!(configure.success(), "cmake configure failed");

        let build = Command::new("cmake")
            .args([
                "--build",
                build_dir.to_str().expect("non-UTF8 build path"),
                "--parallel",
            ])
            .status()
            .expect("failed to execute cmake build");
        assert!(build.success(), "cmake build failed");

        // Stage Scintilla Cocoa cursor/info-bar assets (HiDPI .tiff + .png) at
        // the top level of bundled-resources/ so Tauri places them directly inside
        // SciTE++.app/Contents/Resources/ where ScintillaView.mm loads them.
        let scintilla_res = build_dir.join("scintilla_resources");
        copy_matching_files(&scintilla_res, &bundled_dir, &["tiff", "png"]);

        for required in [
            "mac_cursor_busy.tiff",
            "mac_cursor_flipped.tiff",
            "info_bar_bg.tiff",
        ] {
            let p = bundled_dir.join(required);
            assert!(
                p.is_file(),
                "expected generated Scintilla cursor/resource missing: {}",
                p.display()
            );
        }

        // Stage upstream SciTE .properties files for default syntax/config loading.
        let scite_props_src = repo_root.join("third_party/scite/src");
        let scite_props_dst = bundled_dir.join("properties");
        copy_matching_files(&scite_props_src, &scite_props_dst, &["properties"]);

        println!("cargo:rustc-link-search=native={}", build_dir.display());
        println!("cargo:rustc-link-lib=static=scite_host");
        println!("cargo:rustc-link-lib=static=scite_core");
        println!("cargo:rustc-link-lib=static=scintilla_cocoa");
        println!("cargo:rustc-link-lib=static=scintilla_core");
        println!("cargo:rustc-link-lib=static=lexilla_static");
        println!("cargo:rustc-link-lib=static=lua53");
        println!("cargo:rustc-link-lib=c++");
        println!("cargo:rustc-link-lib=framework=Cocoa");
        println!("cargo:rustc-link-lib=framework=QuartzCore");
        println!("cargo:rustc-link-lib=framework=CoreText");
        println!("cargo:rustc-link-lib=framework=CoreGraphics");
    }

    tauri_build::build();
}
