use std::env;
use std::path::PathBuf;
use std::process::Command;

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let native_dir = manifest_dir.join("../native");
    let out_dir = PathBuf::from(env::var("OUT_DIR").unwrap());
    let build_dir = out_dir.join("native-build");

    println!("cargo:rerun-if-changed=../native/CMakeLists.txt");
    println!("cargo:rerun-if-changed=../native/host_shim.h");
    println!("cargo:rerun-if-changed=../native/host_shim.mm");

    let status = Command::new("cmake")
        .args([
            "-S",
            native_dir.to_str().unwrap(),
            "-B",
            build_dir.to_str().unwrap(),
            "-DCMAKE_BUILD_TYPE=Release",
        ])
        .status()
        .expect("failed to run cmake configure");
    assert!(status.success(), "cmake configure failed");

    let status = Command::new("cmake")
        .args([
            "--build",
            build_dir.to_str().unwrap(),
            "--parallel",
        ])
        .status()
        .expect("failed to run cmake build");
    assert!(status.success(), "cmake build failed");

    println!("cargo:rustc-link-search=native={}", build_dir.display());
    println!("cargo:rustc-link-lib=static=host_shim");
    println!("cargo:rustc-link-lib=static=scintilla_cocoa");
    println!("cargo:rustc-link-lib=static=lexilla_static");
    println!("cargo:rustc-link-lib=c++");
    println!("cargo:rustc-link-lib=framework=Cocoa");
    println!("cargo:rustc-link-lib=framework=QuartzCore");

    tauri_build::build();
}
