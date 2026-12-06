#!/usr/bin/env python3
"""external-android APK 打包脚本——aapt2 link → 塞 lib → zipalign → 签名。

前提：cmake --build build-android -j 已产出 libkwik-android.so（嵌入字节码）。
零 Java/dex（hasCode=false），调试签名用本地 debug.keystore（首跑自动生成）。

用法：python build_apk.py [--install]   # --install = 打包后 adb 安装
"""
import argparse
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
BUILD = HERE / "build-android"
SDK = Path(r"C:\software\android-sdk")
BT = SDK / "android-14"                      # build-tools 34（zip 顶层目录名）
PLATFORM_JAR = SDK / "platforms" / "android-34" / "android.jar"
ADB = Path(r"C:\software\platform-tools\adb.exe")
NDK_CLANG = Path(r"C:\software\android-ndk-r27c\toolchains\llvm\prebuilt"
                 r"\windows-x86_64\bin\clang.exe")
SO = BUILD / "libkwik-android.so"
APK = HERE / "kwik-demo.apk"
KEYSTORE = HERE / "debug.keystore"


def run(cmd, **kw):
    print("  $ " + " ".join(str(c) for c in cmd))
    p = subprocess.run([str(c) for c in cmd], capture_output=True, text=True,
                       encoding="utf-8", errors="replace", **kw)
    if p.returncode != 0:
        print(p.stdout[-2000:] + p.stderr[-2000:])
        sys.exit(f"步骤失败：{cmd[0]}")
    return p.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--install", action="store_true", help="打包后 adb 安装启动")
    args = ap.parse_args()

    if not SO.exists():
        sys.exit("libkwik-android.so 不存在——先 cmake --build build-android -j")

    # ── ① 调试签名库（首跑生成，固定口令 android）──
    if not KEYSTORE.exists():
        run(["keytool", "-genkeypair", "-keystore", KEYSTORE,
             "-alias", "kwik", "-keyalg", "RSA", "-keysize", "2048",
             "-validity", "10000", "-storepass", "android",
             "-keypass", "android",
             "-dname", "CN=KwiK Debug"])
    # JDK8 keytool 生成的是 v1 兼容库；apksigner 需 PKCS12 转换一次
    pkcs12 = HERE / "debug.p12"
    if not pkcs12.exists():
        run(["keytool", "-importkeystore", "-srckeystore", KEYSTORE,
             "-srcstorepass", "android", "-srcalias", "kwik",
             "-destkeystore", pkcs12, "-deststoretype", "PKCS12",
             "-deststorepass", "android", "-destalias", "kwik", "-noprompt"])

    # ── ② aapt2 compile/link：res（自适应启动图标）→ 基础 apk ──
    #    android.jar 提供系统资源符号；编译产物 zip 由 link 消费
    res_zip = BUILD / "res-compiled.zip"
    run([BT / "aapt2.exe", "compile", "--dir", HERE / "res", "-o", res_zip])
    run([BT / "aapt2.exe", "link", "-o", APK,
         "-I", PLATFORM_JAR,
         "--manifest", HERE / "AndroidManifest.xml",
         res_zip,
         "--auto-add-overlay"])

    # ── ③ 塞 so（lib/arm64-v8a/ 固定层级——安装器按 ABI 选装）──
    import zipfile
    with zipfile.ZipFile(APK, "a", zipfile.ZIP_DEFLATED) as z:
        z.write(SO, "lib/arm64-v8a/libkwik-android.so")

    # ── ④ zipalign（apksigner 前置对齐）──
    run([BT / "zipalign.exe", "-f", "4", APK, APK.with_suffix(".aligned.apk")])
    APK.with_suffix(".aligned.apk").replace(APK)

    # ── ⑤ 签名（v2；debug 库）──
    run([BT / "apksigner.bat", "sign",
         "--ks", pkcs12, "--ks-pass", "pass:android",
         "--ks-key-alias", "kwik", "--out", str(APK), str(APK)])

    print(f"APK 就绪：{APK}")
    if args.install:
        run([ADB, "install", "-r", APK])
        run([ADB, "shell", "am", "start",
             "-n", "com.kwik.demo/android.app.NativeActivity"])
        print("已安装并启动——logcat 过滤：adb logcat -s kwik")


if __name__ == "__main__":
    main()
