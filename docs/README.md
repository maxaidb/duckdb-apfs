# APFS Scanner — DuckDB macOS 文件系统扫描扩展

用 SQL 查询你的整个文件系统。APFS Scanner 是一个 DuckDB 扩展，为 macOS 提供类似 Windows Everything 的文件搜索和分析能力。

## 功能特性

- **apfs_scan(path, mode)** — 全量扫描指定目录，返回所有文件元数据（路径、名称、大小、类型、时间、权限等 11 列）
- **apfs_search(keyword)** — 基于 Spotlight 索引的快速文件名搜索，秒级返回百万文件
- **apfs_has_changes(path, since)** — 轻量变更检测，基于 Spotlight 索引检测目录内是否有文件变更
- **增量扫描** — `apfs_scan` 支持 `since` 参数，只返回指定时间后变更的文件
- **双引擎扫描** — Spotlight 模式（秒级，利用 macOS 索引）+ fts 模式（精确，遍历目录树）
- **DuckDB SQL 分析** — 利用列式存储和向量化引擎，对文件系统数据进行排序、过滤、聚合等任意分析
- **Web UI** — 深色主题搜索界面，支持即时搜索、类型过滤、列排序
- **增量更新** — 支持定向刷新单个目录、精准删除文件记录，无需全量重建
- **文件监听** — FSEvents 实时监听文件变更，自动增量更新索引
- **apfs 扩展检测** — Web UI 启动时自动检测 DuckDB 是否包含 apfs 扩展，未加载时显示错误提示

## 快速开始

### 1. 编译扩展

```bash
# 克隆仓库（包含 DuckDB 子模块）
git clone --recurse-submodules https://github.com/<your-username>/duckdb-apfs.git
cd duckdb-apfs

# Release 版本（推荐，搜索性能比 Debug 快 40-80 倍）
make

# Debug 版本（仅用于开发调试 C++ 扩展代码）
make debug
```

编译产物位置：

| 版本 | DuckDB CLI（内含 apfs 扩展） | 动态扩展文件 |
|------|------|------|
| **Release（推荐）** | `build/release/duckdb` (~42MB) | `build/release/extension/apfs/apfs.duckdb_extension` |
| Debug | `build/debug/duckdb` (~554MB) | `build/debug/extension/apfs/apfs.duckdb_extension` |

> **重要**：Debug 版因为 `-O0` 无优化 + `D_ASSERT` 断言检查，搜索 248 万文件时 ILIKE 查询慢 40-80 倍（Debug 31s vs Release 0.5s）。**Web UI 服务必须使用 Release 版或系统安装的 DuckDB**。详见 [设计文档 § 9.2](design.md#92-debug-vs-release-构建性能差异)。

### 2. 使用 DuckDB CLI

```bash
# 启动 CLI
./build/release/duckdb
```

```sql
-- Spotlight 快速搜索（实时，无需建表）
SELECT * FROM apfs_search('report') LIMIT 20;

-- 全量扫描并存入表
CREATE TABLE files AS SELECT * FROM apfs_scan('/', 'spotlight');

-- 分析查询（毫秒级）
SELECT extension, COUNT(*) as cnt,
       SUM(size)/1024/1024/1024 as total_gb
FROM files
GROUP BY extension
ORDER BY total_gb DESC
LIMIT 20;
```

### 3. 启动 Web UI（Go 版本，可选）

> **注意**：Web UI 是一个独立项目，不包含在本扩展仓库中。以下为使用说明。

```bash
# 编译 Go 服务（单个二进制，无外部依赖）
cd /path/to/apfs-web-ui
go build -o apfs-scanner .

# 启动（自动检测 duckdb 二进制：release > debug > system）
./apfs-scanner

# 或手动指定 duckdb 路径和端口
./apfs-scanner -duckdb /path/to/duckdb -addr :8999

# 浏览器打开 http://localhost:8999
```

**启动参数说明：**

| 参数 | 默认值 | 说明 |
|------|--------|------|
| `-duckdb` | 自动检测 | DuckDB CLI 二进制路径。自动查找顺序：`build/release/duckdb` → `build/debug/duckdb` → `~/.duckdb/cli/latest/duckdb` → PATH 中的 `duckdb` |
| `-addr` | `:8999` | HTTP 监听地址和端口 |
| `-db` | `~/.apfs-scanner/files.duckdb` | 持久化数据库文件路径 |
| `-no-watch` | `false` | 禁用文件系统监听（不自动更新索引） |

**apfs 扩展检测**：Go 服务启动时会自动检测 DuckDB 二进制是否包含 apfs 扩展。如果未包含：
- 终端输出 `ERROR: DuckDB binary does NOT have the apfs extension`
- Web UI 状态栏显示红色错误提示
- 索引功能不可用，但服务器仍可启动（便于诊断问题）

## 将 apfs 扩展给其他 DuckDB 使用

### 方式一：分发编译好的 DuckDB CLI（最简单）

```bash
# 编译后直接分发这个文件（约 42MB）
cp build/release/duckdb /target/path/

# 接收方直接使用，无需任何配置
./duckdb -c "SELECT * FROM apfs_search('test') LIMIT 5;"
```

### 方式二：分发 .duckdb_extension 动态库

```bash
# 编译产物
ls build/release/extension/apfs/apfs.duckdb_extension

# 接收方加载（需要版本匹配的 DuckDB + macOS 同架构）
SET allow_unsigned_extensions = true;
LOAD '/path/to/apfs.duckdb_extension';
```

**注意**：扩展版本必须与 DuckDB 版本严格匹配，未签名扩展需要 `allow_unsigned_extensions=true`。

### 方式三：Web UI 一体化分发

> **注意**：Web UI 是独立项目，需单独获取 apfs-scanner 二进制。

只需两个文件即可在任何 macOS 上运行：

```bash
cp /path/to/apfs-scanner /target/
cp build/release/duckdb /target/
./apfs-scanner -duckdb ./duckdb -addr :8999
```

详见 [构建指南 §5](build-guide.md#5-扩展分发方式)。

## SQL 使用示例

### 文件搜索

```sql
SELECT * FROM apfs_search('config');
SELECT * FROM apfs_search('*.pdf');
```

### 全量扫描

```sql
CREATE TABLE files AS SELECT * FROM apfs_scan('/', 'spotlight');
CREATE TABLE files AS SELECT * FROM apfs_scan('/Users/max', 'fts');
CREATE OR REPLACE TABLE files AS SELECT * FROM apfs_scan('/', 'spotlight');
```

### 文件分析

```sql
-- 最大的 20 个文件
SELECT name, path, size/1024/1024 as mb
FROM files WHERE file_type = 'file'
ORDER BY size DESC LIMIT 20;

-- 各扩展名占用空间统计
SELECT extension, COUNT(*) as cnt, SUM(size)/1024/1024/1024 as gb
FROM files WHERE file_type = 'file'
GROUP BY extension ORDER BY gb DESC;

-- 查找大于 1GB 的视频文件
SELECT name, path, size/1024/1024/1024 as gb
FROM files
WHERE extension IN ('mp4', 'mkv', 'avi', 'mov') AND size > 1024*1024*1024
ORDER BY size DESC;

-- 查找可能的重复文件（同名同大小）
SELECT name, size, COUNT(*) as copies
FROM files WHERE file_type = 'file'
GROUP BY name, size HAVING copies > 1
ORDER BY size DESC;

-- 最近 7 天修改过的文件
SELECT name, path, modified_at FROM files
WHERE modified_at > current_timestamp - interval '7 days'
ORDER BY modified_at DESC;
```

## 返回列定义

| 列名 | 类型 | 说明 |
|------|------|------|
| path | VARCHAR | 完整文件路径 |
| name | VARCHAR | 文件名 |
| extension | VARCHAR | 扩展名（不含 `.`） |
| size | BIGINT | 文件大小（字节） |
| file_type | VARCHAR | 类型：`file` / `directory` / `symlink` / `other` |
| modified_at | TIMESTAMP | 最后修改时间 |
| created_at | TIMESTAMP | 创建时间 |
| accessed_at | TIMESTAMP | 最后访问时间 |
| permissions | VARCHAR | 权限字符串（如 `rwxr-xr-x`），Spotlight 模式返回 NULL |
| owner | VARCHAR | 所有者用户名，Spotlight 模式返回 NULL |
| depth | INTEGER | 相对于扫描根目录的深度 |

## 权限说明

| 使用方式 | 权限需求 |
|---------|---------|
| `apfs_search()` | 无需额外权限 |
| `apfs_scan(path, 'spotlight')` | 无需额外权限 |
| `apfs_scan(path, 'fts')` | 需要 Full Disk Access（扫描受保护目录时） |
| `apfs_has_changes()` | 无需额外权限 |

授权步骤：系统设置 → 隐私与安全性 → 完全磁盘访问权限 → 添加终端应用

## 项目结构

```
duckdb-apfs/
├── src/                              ← C++ 扩展源码
│   ├── apfs_extension.cpp            # 扩展入口 + 函数注册
│   ├── apfs_fts_scanner.cpp          # fts(3) 目录遍历引擎
│   ├── apfs_spotlight_scanner.cpp    # Spotlight MDQuery 引擎 + apfs_search
│   ├── apfs_has_changes.cpp          # 变更检测标量函数
│   ├── apfs_utils.cpp                # 工具函数（UTF-8、权限、扩展名）
│   └── include/                      # 头文件
├── test/sql/apfs/                    ← 8 个 sqllogictest 测试文件
├── docs/                             # 文档
├── duckdb/                           ← DuckDB 源码（git submodule）
├── extension-ci-tools/               ← CI 工具链（git submodule）
├── CMakeLists.txt                    # 扩展构建配置
├── Makefile                          # 快捷编译命令
└── extension_config.cmake            # DuckDB 扩展注册
```

> 项目已采用 Out-of-tree 独立仓库模式（基于 [duckdb/extension-template](https://github.com/duckdb/extension-template)），扩展可独立编译和分发。详见 [设计文档 §15](design.md#15-项目结构与仓库规划)。

## 插件工作原理

### 编译时

```
src/*.cpp
    │
    ├── build_static_extension(apfs)  → apfs_extension.a → 链入 duckdb CLI
    │
    └── build_loadable_extension(apfs) → apfs.duckdb_extension（可动态加载）
```

### 运行时（SQL 执行流程）

```
SELECT * FROM apfs_scan('/Users/max', 'fts')
    │
    ├── Bind: 解析参数 → 定义 11 列 schema
    ├── Init: fts_open("/Users/max") 初始化遍历
    └── Scan: 循环 fts_read() → 每次填充 2048 行 DataChunk
         │
         ▼
    DuckDB 执行引擎处理 WHERE/ORDER BY/GROUP BY
         │
         ▼
    返回 QueryResult
```

## 文档

- [技术设计文档](design.md) — 架构、方案对比、数据策略、API 设计、仓库规划
- [构建指南](build-guide.md) — 编译步骤、CMake 配置、扩展分发、开发规范

## 技术栈

- **扩展**: C++11, DuckDB Extension Framework
- **扫描引擎**: POSIX fts(3) + macOS Spotlight MDQuery API
- **后端**: Go 1.21+（推荐，单二进制部署）
- **前端**: HTML5 + Tailwind CSS + JavaScript
- **平台**: macOS only (APFS/HFS+)
