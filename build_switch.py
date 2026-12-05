#!/usr/bin/env python3
"""使用 switch-wsl 工具链编译并打包《勇者之路》Switch NRO/NSP。"""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
WSL_ROOT = ROOT.parents[1]
TOOLCHAIN = Path(os.environ.get("SWITCH_TOOLCHAIN", WSL_ROOT / "toolchains/switch"))
def _resolve_sdk() -> Path:
    """解析 devkitPro SDK 路径。

    优先使用随项目提供的工具链;仅当环境变量 DEVKITPRO 指向一个**确实带
    portlibs/SDL2** 的安装时才采用它。WSL 的登录 shell 常预设
    DEVKITPRO=/opt/devkitpro(不含 portlibs),若直接采信会在编译 SDL2 相关源
    文件时报 "SDL.h: No such file or directory"。
    """
    candidate = Path(os.environ.get("DEVKITPRO", TOOLCHAIN / "sdk/opt/devkitpro"))
    if (candidate / "portlibs/switch/include/SDL2/SDL.h").is_file():
        return candidate
    return TOOLCHAIN / "sdk/opt/devkitpro"


SDK = _resolve_sdk()
HACBREWPACK = Path(os.environ.get("HACBREWPACK", TOOLCHAIN / "hacbrewpack/hacbrewpack"))
KEYS = Path(os.environ.get("SWITCH_KEYS", WSL_ROOT / ".switch/prod.keys"))

TITLE_ID = "0100f0e0d0c0c000"
TITLE = "勇者之路"
PUBLISHER = "无言独上西楼"
VERSION = "0.0.1"


def file_sha256(path: Path) -> str:
    """计算文件 SHA256 摘要。"""
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def run(cmd: list[str], *, cwd: Path = ROOT, env: dict[str, str] | None = None) -> None:
    """打印并执行构建命令。"""
    print("+", " ".join(cmd), flush=True)
    subprocess.run(cmd, cwd=cwd, env=env, check=True)


def build_nacp(out_nacp: Path) -> None:
    """生成对齐真机可用模板的 NACP，并用 UTF-8 写入中文标题。"""
    nacptool = SDK / "tools/bin/nacptool"
    run([str(nacptool), "--create", "HeroRoad", "WestTower", VERSION, str(out_nacp), f"--titleid={TITLE_ID}"])
    data = bytearray(out_nacp.read_bytes())
    if len(data) != 0x4000:
        raise SystemExit(f"Unexpected NACP size: {len(data):#x}")

    title_bytes = TITLE.encode("utf-8")
    pub_bytes = PUBLISHER.encode("utf-8")
    if len(title_bytes) > 0x1FF or len(pub_bytes) > 0xFF:
        raise SystemExit("NACP title or publisher exceeds UTF-8 limit")
    for slot in range(16):
        base = slot * 0x300
        data[base : base + 0x300] = b"\x00" * 0x300
        data[base : base + len(title_bytes)] = title_bytes
        data[base + 0x200 : base + 0x200 + len(pub_bytes)] = pub_bytes

    # 参考 vera20k-switch 已在 22.5.0 真机运行的 NACP 结构：
    # 保持 nacptool 默认 SupportedLanguageFlag (0x0BFF，避免中文环境缺少对应语种图标)，
    # 同时开启 StartupUserAccount=1 并设置标准 UserAccountSaveDataSize。
    data[0x3025] = 1
    data[0x3026] = 0
    struct.pack_into("<QQQ", data, 0x3078, int(TITLE_ID, 16), 64 * 1024 * 1024, 16 * 1024 * 1024)
    out_nacp.write_bytes(bytes(data))


def verify_nsp(nsp_path: Path, log_dir: Path) -> None:
    """使用 hactool 验证生成的三个 NCA 完整性、NPDM 签名与中文 NACP。"""
    log_dir.mkdir(parents=True, exist_ok=True)
    hactool = SDK / "tools/bin/hactool"
    with tempfile.TemporaryDirectory(prefix="nsp-verify-", dir=log_dir) as tmp:
        extracted = Path(tmp)
        listing = subprocess.run(
            [str(hactool), "-k", str(KEYS), "--suppresskeys", "--disablekeywarns",
             "-t", "pfs0", "-x", f"--outdir={extracted}", str(nsp_path)],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=True,
        )
        (log_dir / "pfs0.log").write_text(listing.stdout)
        files = list(extracted.iterdir())
        if len(files) != 3 or any(not f.name.endswith(".nca") for f in files):
            raise SystemExit("NSP does not contain exactly three NCAs")
        types: set[str] = set()
        for f in files:
            if f.name.split(".")[0] != file_sha256(f)[:32]:
                raise SystemExit(f"NCA content hash mismatch: {f.name}")
            res = subprocess.run(
                [str(hactool), "-k", str(KEYS), "--suppresskeys", "--disablekeywarns", "-t", "nca", "-y", str(f)],
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=True,
            )
            (log_dir / f"{f.name}.log").write_text(res.stdout)
            content = re.search(r"Content Type:\s+(\w+)", res.stdout)
            tid = re.search(r"Title ID:\s+([0-9A-Fa-f]+)", res.stdout)
            if not content or not tid or int(tid.group(1), 16) != int(TITLE_ID, 16):
                raise SystemExit(f"Invalid NCA content or Title ID in {f.name}")
            for line in res.stdout.splitlines():
                if "(FAIL)" in line and not re.match(r"\s*(Fixed-Key Signature|Signature)\s+\(FAIL\):", line):
                    raise SystemExit(f"NCA integrity check failed in {f.name}: {line}")
            if "Superblock Hash (GOOD)" not in res.stdout:
                raise SystemExit(f"Superblock Hash failed in {f.name}")
            if content.group(1) == "Program" and "NPDM Signature (GOOD)" not in res.stdout:
                raise SystemExit("Program NPDM Signature (GOOD) missing")
            types.add(content.group(1))
        if types != {"Program", "Control", "Meta"}:
            raise SystemExit(f"Missing NCA types: {types}")
    print(f"NSP verified OK: Program/Control/Meta, Title ID {TITLE_ID}")


def main() -> int:
    """编译 Switch ELF/NSO/NRO，打包并通过 hactool 校验 NSP。"""
    if not KEYS.is_file():
        raise SystemExit(f"Missing keys file: {KEYS}")
    if not HACBREWPACK.is_file():
        raise SystemExit(f"Missing hacbrewpack binary: {HACBREWPACK}")

    env = os.environ.copy()
    env["DEVKITPRO"] = str(SDK)
    env["PORTLIBS_PATH"] = str(SDK / "portlibs")
    env["PATH"] = f"{SDK / 'devkitA64/bin'}:{SDK / 'tools/bin'}:{SDK / 'portlibs/switch/bin'}:{env.get('PATH', '')}"

    # 1) 清理旧 Switch 产物并编译 ELF / NRO / NSO / NPDM
    shutil.rmtree(ROOT / "build-switch", ignore_errors=True)
    for artifact in (ROOT / "hero-road.elf", ROOT / "hero-road.nro", ROOT / "hero-road.nso",
                     ROOT / "hero-road.npdm", ROOT / "hero-road.nacp", ROOT / "hero-road.map"):
        artifact.unlink(missing_ok=True)
    nproc = os.cpu_count() or 4
    run(["make", f"-j{nproc}"], env=env)

    elf = ROOT / "hero-road.elf"
    nro = ROOT / "hero-road.nro"
    nso = ROOT / "hero-road.nso"
    npdm = ROOT / "hero-road.npdm"

    # 2) 准备 hacBrewPack v3.05 目录
    work = ROOT / "target/nsp-build"
    if work.exists():
        shutil.rmtree(work)
    exefs = work / "exefs"
    control = work / "control"
    output = work / "nsp"
    for d in (exefs, control, output, work / "nca", work / "temp", work / "backup"):
        d.mkdir(parents=True, exist_ok=True)

    run([str(SDK / "tools/bin/elf2nso"), str(elf), str(exefs / "main")], env=env)
    if (exefs / "main").read_bytes()[:4] != b"NSO0":
        raise SystemExit("Invalid NSO0 header")
    run([str(SDK / "tools/bin/npdmtool"), str(ROOT / "packaging/npdm.json"), str(exefs / "main.npdm")], env=env)

    icon_src = ROOT / "packaging/icon.jpg"
    if not icon_src.is_file():
        icon_src = SDK / "libnx/default_icon.jpg"
    shutil.copyfile(icon_src, control / "icon_AmericanEnglish.dat")
    build_nacp(control / "control.nacp")

    # 3) 使用 hacBrewPack v3.05 打包（--noromfs --nologo，素材外置至 sdmc:/switch/hero-road/resources.bin）
    args = [
        str(HACBREWPACK),
        "-k", str(KEYS.resolve()),
        "--titleid", TITLE_ID,
        "--keygeneration", "1",
        "--sdkversion", "000C1100",
        "--exefsdir", str(exefs),
        "--controldir", str(control),
        "--nspdir", str(output),
        "--ncadir", str(work / "nca"),
        "--tempdir", str(work / "temp"),
        "--backupdir", str(work / "backup"),
        "--noromfs",
        "--nologo",
        "--keepncadir",
    ]
    print("+", " ".join(args), flush=True)
    proc = subprocess.run(args, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    sanitized = "\n".join(
        "Key area key: [redacted]" if line.startswith("Key area key") else line
        for line in proc.stdout.splitlines()
    )
    (work / "hacbrewpack.log").write_text(sanitized + "\n", encoding="utf-8")
    proc.check_returncode()

    built_nsp = output / f"{TITLE_ID}.nsp"
    verify_nsp(built_nsp, work / "verification")

    dist = ROOT / "dist"
    out_dir = WSL_ROOT / "outputs/hero-road-switch"
    dist.mkdir(parents=True, exist_ok=True)
    out_dir.mkdir(parents=True, exist_ok=True)

    for target_dir in (dist, out_dir):
        shutil.copyfile(built_nsp, target_dir / "hero-road.nsp")
        shutil.copyfile(nro, target_dir / "hero-road.nro")
        shutil.copyfile(nso, target_dir / "hero-road.nso")
        shutil.copyfile(npdm, target_dir / "hero-road.npdm")

    nsp_sha = file_sha256(dist / "hero-road.nsp")
    nro_sha = file_sha256(dist / "hero-road.nro")
    (out_dir / "hero-road.nsp.sha256").write_text(f"{nsp_sha}  hero-road.nsp\n")
    (out_dir / "hero-road.nro.sha256").write_text(f"{nro_sha}  hero-road.nro\n")
    report = {
        "title": TITLE,
        "publisher": PUBLISHER,
        "version": VERSION,
        "titleId": TITLE_ID,
        "toolchain": str(TOOLCHAIN),
        "hacbrewpack": str(HACBREWPACK),
        "nsp": str(dist / "hero-road.nsp"),
        "nspSize": (dist / "hero-road.nsp").stat().st_size,
        "nspSha256": nsp_sha,
        "nro": str(dist / "hero-road.nro"),
        "nroSize": (dist / "hero-road.nro").stat().st_size,
        "nroSha256": nro_sha,
        "sdmcResources": "sdmc:/switch/hero-road/resources.bin",
    }
    (dist / "nsp-build-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
