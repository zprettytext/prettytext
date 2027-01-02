import os
import subprocess
import shutil
import sys
import datetime
from pathlib import Path


# === 参数解析 ===
if len(sys.argv) != 2:
    print("用法: python build_prettytext.py <版本号，例如: 0.1.2.4>")
    sys.exit(1)

version = sys.argv[1]  # 传入版本号如: 0.1.2.4
version_code = "0"     # 可以根据需要生成一个数字版本号

# === 常量配置 ===
product_name = "PrettyText"
company_name = "PrettyText, Inc."
copyright_text = "PrettyText. All rights reserved."

ROOT = Path(__file__).resolve().parents[1]

# 文件路径
version_header_path = ROOT / "include" / "PrettyUtils" / "PrettyVersion.h"
sln_path = ROOT / "build" / "PrettyText_New.slnx"
nsi_path = ROOT / "install" / "prettytext_install.nsi"
release_folder = ROOT / "release" / "client"

# === 获取 Git 信息 ===
def get_git_info():
    try:
        commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], stderr=subprocess.STDOUT).decode('utf-8').strip()
        branch = subprocess.check_output(['git', 'rev-parse', '--abbrev-ref', 'HEAD'], stderr=subprocess.STDOUT).decode('utf-8').strip()
        return commit, branch
    except Exception:
        return "unknown", "unknown"

git_commit, git_branch = get_git_info()
build_time = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")


# === Step 1: 写入版本头文件 ===
version_header_content = f'''#pragma once

/*
MAJOR.MINOR.TAG.DATE
*/
#define CLIENT_VERSION			"{version}"
#define CLIENT_VERSION_CODE		"{version_code}"
#define CLIENT_VERSION_L		_T("{version}")
#define CLIENT_DISPLAY_VERSION	"{version}"
#define CLIENT_MSI_VERSION_L	_T("{version}")

#define BIN_VERSION				"{version}"
#define BIN_VERSION_RAW		{version.replace(".", ",")}

#define BIN_PRODUCT_NAME	"{product_name}"
#define BIN_COMPANY_NAME	"{company_name}"
#define BIN_LEGAL_COPYRIGHT	"{copyright_text}"

#define GIT_COMMIT_HASH     "{git_commit}"
#define GIT_BRANCH          "{git_branch}"
#define GIT_COMMIT_HASH_L   _T("{git_commit}")
#define GIT_BRANCH_L        _T("{git_branch}")
#define BUILD_TIME          "{build_time}"
#define BUILD_TIME_L        _T("{build_time}")



#define VERSION_BLOCK_V					\\
	FILEVERSION		BIN_VERSION_RAW		\\
	PRODUCTVERSION		BIN_VERSION_RAW

#define VERSION_BLOCK_INFO				\\
	VALUE "Comments",			BIN_COMPANY_NAME	\\
	VALUE "CompanyName",		BIN_COMPANY_NAME	\\
	VALUE "FileVersion",		BIN_VERSION			\\
	VALUE "InternalName",		BIN_PRODUCT_NAME	\\
	VALUE "LegalCopyright",		BIN_LEGAL_COPYRIGHT	\\
	VALUE "LegalTrademarks",	BIN_COMPANY_NAME	\\
	VALUE "ProductName",		BIN_PRODUCT_NAME	\\
	VALUE "ProductVersion",		BIN_VERSION	\\

#define  PrettyTextAppName "prettytext"
#define  PrettyQUickAppName "prettyquick"
'''


version_header_path.parent.mkdir(parents=True, exist_ok=True)
with open(version_header_path, "w", encoding="utf-8") as f:
    f.write(version_header_content)
print(f"[OK] wrote version header: {version_header_path}")


