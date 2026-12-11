#!/usr/bin/env python3
"""external-android APK 打包脚本——javac/d8(Java 壳) → aapt2 link → 塞 lib+dex → zipalign → 签名。

前提：cmake --build build-android -j 已产出 libkwik-android.so（嵌入字节码）。
Java 壳在 packages/platform/android/java（com.kwik.KwikActivity 窗口壳 +
com.kwik.KwikImeBridge 透明 EditText）；脚本用 javac/d8 生成 classes.dex。
调试签名用本地 debug.keystore（首跑自动生成）。

工具链 Java 版本：d8/apksigner 需 JDK 11+（d8.jar 是 class file 55）。脚本
按 KWIK_JAVA_HOME → JAVA_HOME → 常见安装位置（Android Studio/JBR/JDK）
顺序找可用 JDK，也可显式指定 KWIK_JAVA_HOME。

用法：python build_apk.py [--install]   # --install = 打包后 adb 安装
"""
import argparse
import glob
import os
import re
import shutil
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
JAVA_DIR = (HERE / ".." / ".." / "packages" / "platform" / "android" / "java").resolve()
JAVA_CLASSES = BUILD / "java-classes"
DEX_DIR = BUILD / "dex"


def java_major(home):
    """返回 JDK 主版本（1.8 → 8；17.0.x → 17）；不可用返回 0。"""
    exe = Path(home) / "bin" / ("java.exe" if os.name == "nt" else "java")
    if not exe.exists():
        return 0
    try:
        p = subprocess.run([str(exe), "-version"], capture_output=True, text=True,
                           encoding="utf-8", errors="replace")
    except OSError:
        return 0
    m = re.search(r'version "(\d+)(?:\.(\d+))?', p.stderr + p.stdout)
    if not m:
        return 0
    major = int(m.group(1))
    if major == 1 and m.group(2):
        major = int(m.group(2))
    return major


def find_java_home():
    """定位 JDK 11+：显式环境变量优先，其次常见安装位置，取最高版本。"""
    candidates = []
    for key in ("KWIK_JAVA_HOME", "JAVA_HOME"):
        value = os.environ.get(key)
        if value:
            candidates.append(Path(value))
    candidates += [Path(p) for p in (
        r"C:\Program Files\Android\Android Studio\jbr",
        r"C:\Program Files\Android\Android Studio\jre",
        r"C:\Program Files\Eclipse Adoptium\jdk-21.0.0.35-hotspot",
        r"C:\Program Files\Microsoft\jdk-17.0.0.1-hotspot",
    )]
    candidates += [Path(p) for p in glob.glob(r"C:\Program Files\Java\*")]
    candidates += [Path(p) for p in glob.glob(r"C:\software\*\jbr")]
    candidates += [Path(p) for p in glob.glob(r"C:\software\jdk*")]
    candidates += [Path(p) for p in glob.glob(r"C:\software\*\jdk*")]
    best, best_major = None, 0
    for cand in candidates:
        major = java_major(cand)
        if major >= 11 and major > best_major:
            best, best_major = cand, major
    if best is None:
        sys.exit("未找到 JDK 11+（d8 需要）——安装 JDK 或设 KWIK_JAVA_HOME")
    if best_major:
        print(f"  JDK：{best}（{best_major}）")
    return best


def run(cmd, env=None, **kw):
    print("  $ " + " ".join(str(c) for c in cmd))
    p = subprocess.run([str(c) for c in cmd], capture_output=True, text=True,
                       encoding="utf-8", errors="replace", env=env, **kw)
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

    java_home = find_java_home()
    java_bin = java_home / "bin"
    java_env = os.environ.copy()
    java_env["JAVA_HOME"] = str(java_home)
    java_env["PATH"] = str(java_bin) + os.pathsep + java_env.get("PATH", "")

    # ── ① 调试签名库（首跑生成，固定口令 android）──
    if not KEYSTORE.exists():
        run([java_bin / "keytool", "-genkeypair", "-keystore", KEYSTORE,
             "-alias", "kwik", "-keyalg", "RSA", "-keysize", "2048",
             "-validity", "10000", "-storepass", "android",
             "-keypass", "android",
             "-dname", "CN=KwiK Debug"], env=java_env)
    # 旧 JDK8 keytool 生成的是 JKS；apksigner 需 PKCS12 转换一次
    pkcs12 = HERE / "debug.p12"
    if not pkcs12.exists():
        run([java_bin / "keytool", "-importkeystore", "-srckeystore", KEYSTORE,
             "-srcstorepass", "android", "-srcalias", "kwik",
             "-destkeystore", pkcs12, "-deststoretype", "PKCS12",
             "-deststorepass", "android", "-destalias", "kwik", "-noprompt"], env=java_env)

    # ── ② Java IME 桥 → classes.dex ──
    #    透明 EditText/TextWatcher/选区/EditorAction；无 Java 壳则跳过（native
    #    侧 fail-soft，但系统 IME 不可用）。
    java_sources = sorted(JAVA_DIR.rglob("*.java"))
    dex_path = DEX_DIR / "classes.dex"
    if java_sources:
        if JAVA_CLASSES.exists():
            shutil.rmtree(JAVA_CLASSES)
        JAVA_CLASSES.mkdir(parents=True)
        run([java_bin / "javac", "-source", "8", "-target", "8", "-encoding", "UTF-8",
             "-classpath", PLATFORM_JAR, "-d", JAVA_CLASSES, *java_sources], env=java_env)
        if DEX_DIR.exists():
            shutil.rmtree(DEX_DIR)
        DEX_DIR.mkdir(parents=True)
        classes = sorted(JAVA_CLASSES.rglob("*.class"))
        run([BT / "d8.bat", "--min-api", "26", "--lib", PLATFORM_JAR,
             "--output", DEX_DIR, *classes], env=java_env)

    # ── ③ aapt2 compile/link：res（自适应启动图标）→ 基础 apk ──
    #    android.jar 提供系统资源符号；编译产物 zip 由 link 消费
    res_zip = BUILD / "res-compiled.zip"
    run([BT / "aapt2.exe", "compile", "--dir", HERE / "res", "-o", res_zip], env=java_env)
    run([BT / "aapt2.exe", "link", "-o", APK,
         "-I", PLATFORM_JAR,
         "--manifest", HERE / "AndroidManifest.xml",
         res_zip,
         "--auto-add-overlay"], env=java_env)

    # ── ④ 塞 so + classes.dex（lib/arm64-v8a 固定层级——安装器按 ABI 选装）──
    import zipfile
    with zipfile.ZipFile(APK, "a", zipfile.ZIP_DEFLATED) as z:
        z.write(SO, "lib/arm64-v8a/libkwik-android.so")
        if dex_path.exists():
            z.write(dex_path, "classes.dex")

    # ── ⑤ zipalign（apksigner 前置对齐）──
    run([BT / "zipalign.exe", "-f", "4", APK, APK.with_suffix(".aligned.apk")], env=java_env)
    APK.with_suffix(".aligned.apk").replace(APK)

    # ── ⑥ 签名（v2；debug 库）──
    run([BT / "apksigner.bat", "sign",
         "--ks", pkcs12, "--ks-pass", "pass:android",
         "--ks-key-alias", "kwik", "--out", str(APK), str(APK)], env=java_env)

    print(f"APK 就绪：{APK}")
    if args.install:
        run([ADB, "install", "-r", APK], env=java_env)
        run([ADB, "shell", "am", "start",
             "-n", "com.kwik.demo/com.kwik.KwikActivity"], env=java_env)
        print("已安装并启动——logcat 过滤：adb logcat -s kwik")


if __name__ == "__main__":
    main()
