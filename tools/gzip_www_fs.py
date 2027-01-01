import gzip
import os
import shutil

Import("env")

COMPRESS_EXTS = {".html", ".css", ".js", ".svg"}
UNCOMPRESSED_KEEP = {"sw.js"}

targets = set(COMMAND_LINE_TARGETS)
if targets & {"buildfs", "uploadfs", "uploadfsota"}:
    project_data_dir = env.subst("$PROJECT_DATA_DIR")
    build_dir = env.subst("$BUILD_DIR")
    staged_dir = os.path.join(build_dir, "fs_staged")

    if os.path.exists(staged_dir):
        shutil.rmtree(staged_dir)
    os.makedirs(staged_dir, exist_ok=True)

    # Copy logos verbatim
    src_logos = os.path.join(project_data_dir, "logos")
    if os.path.isdir(src_logos):
        shutil.copytree(src_logos, os.path.join(staged_dir, "logos"))

    # Stage www with deterministic gzip for static shell assets
    src_www = os.path.join(project_data_dir, "www")
    dst_www = os.path.join(staged_dir, "www")
    if os.path.isdir(src_www):
        os.makedirs(dst_www, exist_ok=True)
        for root, _, files in os.walk(src_www):
            rel_root = os.path.relpath(root, src_www)
            target_root = dst_www if rel_root == "." else os.path.join(dst_www, rel_root)
            os.makedirs(target_root, exist_ok=True)
            for fname in sorted(files):
                src_path = os.path.join(root, fname)
                ext = os.path.splitext(fname)[1].lower()
                if ext in COMPRESS_EXTS and fname not in UNCOMPRESSED_KEEP:
                    dst_path = os.path.join(target_root, fname + ".gz")
                    with open(src_path, "rb") as fin:
                        raw = fin.read()
                    with open(dst_path, "wb") as fout:
                        with gzip.GzipFile(filename="", mode="wb", fileobj=fout, compresslevel=9, mtime=0) as gz:
                            gz.write(raw)
                else:
                    shutil.copy2(src_path, os.path.join(target_root, fname))

    env.Replace(PROJECT_DATA_DIR=staged_dir)
    print(f"[gzip_www_fs] Staged gzipped LittleFS assets in {staged_dir}")
