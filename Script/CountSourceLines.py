"""统计 Source 目录下 .h/.cpp 文件的非空行数, 并按代码/注释拆分。"""
import argparse
import os
import sys

SOURCE_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "Source")
EXTENSIONS = (".h", ".cpp")


def classify_file(path):
    """返回 (code_lines, comment_lines) —— 空行不计入这两者。

    按字符扫描 // 和跨行的 /* */ 识别注释, 不区分字符串字面量里出现的这些字符(比如
    "http://..." 会被误判成注释开始)——这是简单启发式的已知局限, 不是精确的 C++ 词法分析。
    一行只要有任何非注释、非空白字符就算作 code, 哪怕它后面还跟着一段注释。
    """
    code_lines = 0
    comment_lines = 0
    in_block_comment = False

    with open(path, "r", encoding="utf-8", errors="ignore") as f:
        for raw_line in f:
            line = raw_line.strip()
            if not line:
                continue

            has_code = False
            i = 0
            n = len(line)
            while i < n:
                if in_block_comment:
                    end = line.find("*/", i)
                    if end == -1:
                        i = n
                    else:
                        in_block_comment = False
                        i = end + 2
                    continue
                if line[i:i + 2] == "//":
                    break
                if line[i:i + 2] == "/*":
                    in_block_comment = True
                    i += 2
                    continue
                if not line[i].isspace():
                    has_code = True
                i += 1

            if has_code:
                code_lines += 1
            else:
                comment_lines += 1

    return code_lines, comment_lines


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exclude", nargs="*", default=[], help="相对 Source 目录要跳过的顶层子目录名, 比如 Test")
    args = parser.parse_args()
    excluded_top_dirs = set(args.exclude)

    # Windows 终端默认代码页不是 UTF-8, 不重设的话中文输出会乱码——不是脚本逻辑的问题。
    sys.stdout.reconfigure(encoding="utf-8")

    total_files = 0
    code_by_ext = {ext: 0 for ext in EXTENSIONS}
    comment_by_ext = {ext: 0 for ext in EXTENSIONS}
    files_by_ext = {ext: 0 for ext in EXTENSIONS}

    for root, dirs, files in os.walk(SOURCE_DIR):
        if os.path.abspath(root) == os.path.abspath(SOURCE_DIR):
            dirs[:] = [d for d in dirs if d not in excluded_top_dirs]

        for name in files:
            ext = os.path.splitext(name)[1].lower()
            if ext not in EXTENSIONS:
                continue

            path = os.path.join(root, name)
            code_lines, comment_lines = classify_file(path)

            total_files += 1
            code_by_ext[ext] += code_lines
            comment_by_ext[ext] += comment_lines
            files_by_ext[ext] += 1

    total_code = sum(code_by_ext.values())
    total_comment = sum(comment_by_ext.values())

    print(f"Source 目录: {SOURCE_DIR}")
    if excluded_top_dirs:
        print(f"排除的顶层目录: {', '.join(sorted(excluded_top_dirs))}")
    print(f"文件总数: {total_files}")
    print(f"非空行总数: {total_code + total_comment}(代码 {total_code}, 注释 {total_comment})")
    print()
    for ext in EXTENSIONS:
        print(f"  {ext}: {files_by_ext[ext]} 个文件, 代码 {code_by_ext[ext]} 行, 注释 {comment_by_ext[ext]} 行")


if __name__ == "__main__":
    main()
