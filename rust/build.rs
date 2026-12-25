// Встраивание иконки и манифеста в Windows-сборку (MinGW windres).
fn main() {
    println!("cargo:rerun-if-changed=assets/sysmon.ico");
    println!("cargo:rerun-if-changed=assets/app.manifest");
    println!("cargo:rerun-if-changed=build.rs");
    if std::env::var("CARGO_CFG_TARGET_OS").unwrap_or_default() == "windows" {
        let out = std::path::PathBuf::from(std::env::var("OUT_DIR").unwrap());
        let obj = out.join("sysmon_res.o");
        let rc = out.join("sysmon.rc");
        std::fs::write(
            &rc,
            "1 ICON \"sysmon.ico\"\n1 24 \"app.manifest\"\n1 VERSIONINFO\nFILEVERSION 3,0,0,0\nPRODUCTVERSION 3,0,0,0\nFILEOS 0x4L\nFILETYPE 0x1L\nBEGIN\n  BLOCK \"StringFileInfo\"\n  BEGIN\n    BLOCK \"040904B0\"\n    BEGIN\n      VALUE \"CompanyName\", \"SysMon\"\n      VALUE \"FileDescription\", \"SysMon - system monitor and administration tool (Rust 3.0)\"\n      VALUE \"FileVersion\", \"3.0.0.0\"\n      VALUE \"InternalName\", \"SysMon\"\n      VALUE \"LegalCopyright\", \"SysMon 3.0\"\n      VALUE \"OriginalFilename\", \"SysMon.exe\"\n      VALUE \"ProductName\", \"SysMon\"\n      VALUE \"ProductVersion\", \"3.0\"\n    END\n  END\n  BLOCK \"VarFileInfo\"\n  BEGIN\n    VALUE \"Translation\", 0x409, 1200\n  END\nEND\n",
        )
        .expect("write rc");
        let windres =
            std::env::var("WINDRES").unwrap_or_else(|_| "x86_64-w64-mingw32-windres".to_string());
        let assets = std::path::Path::new("assets");
        let st = std::process::Command::new(&windres)
            .current_dir(assets)
            .args([
                "-O",
                "coff",
                "-i",
                rc.to_str().unwrap(),
                "-o",
                obj.to_str().unwrap(),
            ])
            .status()
            .expect("failed to run windres");
        if !st.success() {
            panic!("windres failed");
        }
        println!("cargo:rustc-link-arg={}", obj.display());
    }
}
