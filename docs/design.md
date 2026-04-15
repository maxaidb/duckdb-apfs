# APFS — 技术设计文档

## 0. 开发状态总览

> **最后更新：2026-03-08**

### 功能完成状态

| 模块 | 功能 | 状态 | 说明 |
|------|------|------|------|
| **C++ 扩展核心** | | | |
| | `apfs_scan(path, 'fts')` — POSIX fts 目录遍历 | ✅ 已完成 | 支持递归遍历，返回 11 列元数据 |
| | `apfs_scan(path, 'spotlight')` — Spotlight 索引扫描 | ✅ 已完成 | 秒级全盘扫描，利用 macOS mds 索引 |
| | `apfs_search(keyword)` — Spotlight 快速搜索 | ✅ 已完成 | 实时搜索，支持通配符 |
| | CMake 构建集成 (静态+动态) | ✅ 已完成 | `build_static_extension` + `build_loadable_extension` |
| | sqllogictest 测试 (6个) | ✅ 已完成 | load/fts/spotlight/search/errors/sql_integration |
| | `apfs_image(path)` — APFS 镜像离线解析 | ⬜ 未开始 | Phase 2，设计已完成 |
| | `apfs_has_changes(path, since)` — 变更检测标量函数 | ⬜ 未开始 | 基于 Spotlight 索引检测目录变更 |
| | `apfs_scan(path, mode, since=...)` — 增量扫描参数 | ⬜ 未开始 | 只返回指定时间后变更的文件 |
| **Web UI (Go 后端)** | | | |
| | HTTP API（search/browse/scan/refresh/stats/files/open） | ✅ 已完成 | 7 个 API 端点 |
| | 持久化 DuckDB 数据库索引 | ✅ 已完成 | `~/.apfs-scanner/files.duckdb` |
| | FSEvents 文件系统监听 | ✅ 已完成 | 实时增量更新索引 |
| | 定向刷新单个目录 | ✅ 已完成 | DELETE + INSERT 精准刷新 |
| | DuckDB 二进制自动检测 (release > debug > system) | ✅ 已完成 | 优先选择带 apfs 扩展的二进制 |
| | apfs 扩展加载检测 + UI 错误提示 | ✅ 已完成 | 启动时检测，UI 红色状态提示 |
| | 路径片段搜索 (name + path 同时匹配) | ✅ 已完成 | 支持 `.duckdb/cli/latest` 等路径片段 |
| | 嵌入式前端 (embed.FS) | ✅ 已完成 | 单二进制部署 |
| **Web UI (前端)** | | | |
| | 深色主题搜索界面 | ✅ 已完成 | Tailwind CSS |
| | 即时搜索 + debounce | ✅ 已完成 | 300ms debounce |
| | 列排序 + 类型过滤 | ✅ 已完成 | |
| | 文件打开（Finder/VS Code） | ✅ 已完成 | |
| | 索引状态 + 进度显示 | ✅ 已完成 | |
| **文档** | | | |
| | 技术设计文档 (design.md) | ✅ 已完成 | 本文档 |
| | 构建指南 (build-guide.md) | ✅ 已完成 | |
| | README.md | ✅ 已完成 | |
| **待开发（Phase 1.5：变更检测）** | | | |
| | `apfs_has_changes()` 标量函数 | ⬜ 未开始 | 轻量变更检测，纯 SQL 无需后台进程 |
| | `apfs_scan` 增量参数 `since` | ⬜ 未开始 | 增量扫描，毫秒级更新 |
| **待开发（Phase 2+）** | | | |
| | APFS 镜像解析 (`apfs_image`) | ⬜ 未开始 | 详见 §5.3 |
| | 加密卷支持 (FileVault) | ⬜ 未开始 | Phase 3 |
| | APFS 快照读取 | ⬜ 未开始 | Phase 3 |
| | 文件内容搜索 (全文检索) | ⬜ 未开始 | Phase 3 |
| | 文件哈希计算 (md5/sha256) | ⬜ 未开始 | Phase 3 |
| | Out-of-tree 扩展独立仓库迁移 | ⬜ 未开始 | 见 §15 仓库结构规划 |

## 1. 项目概述

APFS 是一个**独立的 DuckDB C++ 扩展**，提供两大核心能力：

1. **活跃文件系统扫描**：为 macOS 用户提供类似 Windows Everything 的文件系统快速搜索和分析能力，通过 Spotlight 索引或 POSIX fts 遍历获取文件元数据
2. **APFS 镜像离线解析**：直接读取 APFS 格式的磁盘镜像文件（`.dmg`、`.sparseimage`、raw image 等），解析其内部文件系统结构，无需挂载即可通过 SQL 查询镜像中的所有文件信息

扩展通过注册 Table Function，用户可以在 DuckDB CLI 中使用标准 SQL 查询文件元数据——文件名、路径、大小、类型、时间戳、权限等，并利用 DuckDB 的列式存储和向量化执行引擎进行高速分析。

**核心设计原则**：插件本身是完全独立的，不依赖任何外部服务。用户只需编译 DuckDB 并加载扩展，即可在命令行中通过 SQL 查询文件系统。Web UI 是一个**独立的辅助工具**，方便用户通过浏览器进行可视化操作，但不是插件运行的必要条件。

### 1.1 DuckDB CLI 使用示例

```sql
-- 加载扩展
LOAD apfs;

-- ==========================================
-- 场景 A：扫描当前活跃文件系统
-- ==========================================

-- 直接在 CLI 中搜索文件
SELECT * FROM apfs_search('report');

-- 扫描并分析
CREATE TABLE files AS SELECT * FROM apfs_scan('/', 'spotlight');
SELECT extension, COUNT(*) as cnt, SUM(size)/1024/1024 as mb
FROM files GROUP BY extension ORDER BY mb DESC LIMIT 20;

-- ==========================================
-- 场景 B：解析 APFS 磁盘镜像（无需挂载）
-- ==========================================

-- 解析 DMG 镜像中的所有文件
SELECT * FROM apfs_image('/path/to/backup.dmg');

-- 分析镜像中的大文件
SELECT path, name, size/1024/1024 as mb
FROM apfs_image('/path/to/forensic.raw')
WHERE size > 100 * 1024 * 1024
ORDER BY size DESC;

-- 对比两个镜像的文件差异
SELECT a.path, a.size as size_old, b.size as size_new
FROM apfs_image('/path/to/old.dmg') a
FULL OUTER JOIN apfs_image('/path/to/new.dmg') b
ON a.path = b.path
WHERE a.size != b.size OR a.path IS NULL OR b.path IS NULL;
```

```
┌───────────┬───────┬──────────┐
│ extension │  cnt  │    mb    │
│  varchar  │ int64 │  double  │
├───────────┼───────┼──────────┤
│ dylib     │ 12847 │ 18234.56 │
│ png       │ 45623 │  8912.34 │
│ pdf       │  8234 │  6543.21 │
│ mp4       │   342 │  5678.90 │
│ ...       │   ... │      ... │
└───────────┴───────┴──────────┘
```

## 2. 系统架构

项目由两个**完全独立**的部分组成：

### 2.1 核心：DuckDB 扩展（独立运行）

扩展本身不依赖任何外部服务，编译后通过 `LOAD apfs` 加载，直接在 DuckDB CLI 或任何 DuckDB 绑定（Python、Node.js、Java 等）中使用。

```
┌──────────────────────────────────────────────────────────────────────┐
│                DuckDB (CLI / Python API / 任意绑定)                    │
│                                                                        │
│  ┌──────────────────────────────────────────────────────────────┐    │
│  │                    APFS Extension (C++ 扩展)                   │    │
│  │                                                                │    │
│  │  ┌──────────────┐  ┌───────────────┐  ┌──────────────────┐   │    │
│  │  │  apfs_scan    │  │  apfs_search   │  │  apfs_image      │   │    │
│  │  │  TableFunction│  │  TableFunction │  │  TableFunction   │   │    │
│  │  └──┬───────┬───┘  └───────┬───────┘  └────────┬─────────┘   │    │
│  │     │       │              │                    │              │    │
│  │  ┌──▼──┐ ┌──▼──────────┐  │  ┌─────────────────▼───────────┐ │    │
│  │  │ fts │ │  Spotlight   │  │  │  APFS Image Parser          │ │    │
│  │  │(3)  │ │  MDQuery     │  │  │  (Container→Volume→B-Tree)  │ │    │
│  │  └──┬──┘ └──┬──────────┘  │  └─────────────────┬───────────┘ │    │
│  │     │       │              │                    │              │    │
│  │     │       │     ┌────────▼────────┐           │              │    │
│  │     │       │     │  Spotlight       │           │              │    │
│  │     │       │     │  MDQuery         │           │              │    │
│  │     │       │     └────────┬────────┘           │              │    │
│  │     │       │              │                    │              │    │
│  └─────┼───────┼──────────────┼────────────────────┼──────────────┘    │
│        │       │              │                    │                    │
└────────┼───────┼──────────────┼────────────────────┼────────────────────┘
         │       │              │                    │
┌────────▼───────▼──────────────▼────────────────────▼────────────────────┐
│                                                                          │
│  ┌──────────────────┐  ┌──────────────────────┐  ┌────────────────────┐ │
│  │ 目录树            │  │ Spotlight 索引 (mds)  │  │ APFS 磁盘镜像文件  │ │
│  │ (物理遍历)        │  │ (预建索引，秒级查询)  │  │ (.dmg/.raw/.img)  │ │
│  └──────────────────┘  └──────────────────────┘  └────────────────────┘ │
│                                                                          │
│          macOS 活跃文件系统 (APFS)              离线镜像文件              │
└──────────────────────────────────────────────────────────────────────────┘
```

### 2.2 可选：Web UI（独立辅助工具）

Web UI 是一个独立项目，通过 DuckDB Python API 加载扩展，提供浏览器界面方便可视化操作。**不是插件的组成部分**，不影响插件的编译和使用。

```
┌──────────────────────────────────────────────────────────────────┐
│                         Web UI (index.html)                      │
│  ┌────────────┐  ┌──────────────┐  ┌───────────┐  ┌──────────┐ │
│  │ 搜索框      │  │ 文件类型过滤  │  │ 排序控制   │  │ 结果表格  │ │
│  └─────┬──────┘  └──────┬───────┘  └─────┬─────┘  └─────┬────┘ │
│        └────────────────┼────────────────┼───────────────┘      │
│                         │ HTTP fetch (JSON)                      │
└─────────────────────────┼────────────────────────────────────────┘
                          │
┌─────────────────────────┼────────────────────────────────────────┐
│                  Python 后端 (FastAPI)                            │
│                         │                                        │
│  ┌──────────────────────▼──────────────────────────────────┐    │
│  │              DuckDB Python API                           │    │
│  │              conn.load_extension('apfs')                 │    │
│  └──────────────────────────────────────────────────────────┘    │
└──────────────────────────────────────────────────────────────────┘
```

### 2.3 组件关系

| 组件 | 性质 | 依赖关系 |
|------|------|---------|
| **DuckDB 扩展** (`extension/apfs/`) | 核心，独立运行 | 仅依赖 DuckDB 和 macOS SDK |
| **Web UI** (`apfs/ui/`) | 可选，独立项目 | 依赖已编译的 DuckDB + apfs 扩展 |

> 用户可以**只编译和使用插件**，完全不需要 Python 或 Web UI。Web UI 只是提供了一个更友好的操作界面。

### 2.4 功能模块划分

| 模块 | Table Function | 数据来源 | 开发阶段 |
|------|---------------|---------|---------|
| **活跃文件系统扫描** | `apfs_scan(path, mode)` | macOS Spotlight / POSIX fts | **Phase 1（当前）** |
| **活跃文件系统搜索** | `apfs_search(keyword)` | macOS Spotlight MDQuery | **Phase 1（当前）** |
| **APFS 镜像解析** | `apfs_image(image_path)` | APFS 磁盘镜像文件 | **Phase 2（设计完成，待开发）** |

## 3. 数据获取方案

### 3.1 方案对比

| 方案 | 原理 | 速度 | 覆盖范围 | 权限要求 |
|------|------|------|---------|---------|
| **Spotlight MDQuery** | 查询 macOS 内置索引数据库 | 极快：百万文件 1-3 秒 | 仅已索引目录 | 无需特殊权限 |
| **POSIX fts(3)** | 递归遍历目录树 + stat | 较慢：全盘 30-120 秒 | 所有可访问目录 | 需要 Full Disk Access |
| **searchfs()** | 直接搜索 APFS Catalog B-Tree | 非常快 | 仅当前卷宗 | 同 fts |
| **Python os.walk** | readdir + stat (Python 层) | 最慢 | 所有可访问目录 | 同 fts |

### 3.2 选型决策

采用 **Spotlight MDQuery（主）+ POSIX fts(3)（辅）** 双引擎方案：

- **Spotlight MDQuery** 作为默认扫描引擎：利用 macOS 后台进程 `mds` 持续维护的索引数据库，实现秒级全盘文件检索，覆盖绝大多数用户场景
- **POSIX fts(3)** 作为备选引擎：当需要扫描 Spotlight 未索引的目录（如 `/tmp`、外部磁盘、加密分区）时使用，或用户关闭了 Spotlight 时回退

### 3.3 为什么不选 searchfs()

- API 陈旧，Apple 文档稀少，维护风险高
- 搜索条件有限（仅支持文件名、大小、时间等基础属性）
- 仅支持 HFS+/APFS 卷宗，网络卷和外部 FAT32/exFAT 磁盘不支持
- Spotlight MDQuery 在功能和速度上已能满足需求

## 4. 数据策略

### 4.1 核心决策：扫描存储 + 按需刷新

| 场景 | 策略 | 理由 |
|------|------|------|
| **实时文件搜索** | 每次直接走 Spotlight MDQuery | Spotlight 本身是索引数据库，1-3 秒即可返回，无需额外缓存 |
| **全量分析查询** | 先扫描存入 DuckDB 表，再在表上查询 | 排序/过滤/聚合等分析操作需要反复查询同一份数据，DuckDB 列式存储可实现毫秒级响应 |
| **数据刷新** | 手动/定时刷新（重建表） | Spotlight 重新扫描仅 1-3 秒，不做 FSEvents 增量更新以降低复杂度 |

### 4.2 使用流程

```
用户首次使用
    │
    ├─── 场景 A：实时搜索 ──────────────────────────────────────┐
    │    SELECT * FROM apfs_search('keyword')                    │
    │    → 直接走 Spotlight，每次 1-3 秒返回                      │
    │                                                            │
    ├─── 场景 B：全量分析 ──────────────────────────────────────┐│
    │    1. CREATE TABLE files AS                                ││
    │       SELECT * FROM apfs_scan('/', 'spotlight');            ││
    │       → 首次扫描存表（1-3 秒）                              ││
    │                                                            ││
    │    2. SELECT ... FROM files WHERE ... ORDER BY ...;        ││
    │       → 后续所有查询毫秒级                                  ││
    │                                                            ││
    │    3. 需要刷新时：                                          ││
    │       CREATE OR REPLACE TABLE files AS                     ││
    │       SELECT * FROM apfs_scan('/', 'spotlight');            ││
    │       → 重建表（1-3 秒）                                    ││
    │                                                            ││
    └────────────────────────────────────────────────────────────┘│
                                                                  │
    CLI 重新执行 CREATE OR REPLACE TABLE 即可刷新 ──────────────┘
    （Web UI 可提供 "刷新索引" 按钮触发同样操作）
```

### 4.3 刷新策略

**职责划分**：DuckDB C++ 扩展是无状态的 TableFunction，不包含任何定时器或后台线程。刷新逻辑由上层（CLI 用户手动执行 / Web UI 后端定时触发）负责。

#### CLI 场景：手动刷新

```sql
-- 手动刷新（重建表）
CREATE OR REPLACE TABLE files AS SELECT * FROM apfs_scan('/', 'spotlight');

-- 或者不存表，每次直接查（适合小范围扫描）
SELECT * FROM apfs_scan('/Users/max/Documents', 'spotlight') WHERE extension = 'pdf';
```

#### Web UI 场景：手动 + 可配置自动刷新

Web UI 提供两种刷新方式，**默认关闭自动刷新**，用户按需开启：

| 方式 | 触发方式 | 说明 |
|------|---------|------|
| **手动刷新** | 点击"刷新索引"按钮 | 后端调用 `CREATE OR REPLACE TABLE files AS SELECT * FROM apfs_scan(...)` |
| **自动刷新** | 前端 `setInterval` 定时调用 `/api/refresh` | 可选间隔：1 / 5 / 10 分钟，默认关闭 |

**前端交互设计**：

```
┌──────────────────────────────────────────────────────────┐
│ 索引状态：2,345,678 个文件 │ 最后更新：3 分钟前          │
│                                                          │
│ [🔄 刷新索引]  [⚙️ 自动刷新: 关闭 ▾]                    │
│                     ├── 关闭（默认）                      │
│                     ├── 每 1 分钟                         │
│                     ├── 每 5 分钟                         │
│                     └── 每 10 分钟                        │
└──────────────────────────────────────────────────────────┘
```

**后端实现**：

```python
# /api/refresh - 手动/自动刷新触发的接口
@app.post("/api/refresh")
async def refresh_index():
    conn.execute("CREATE OR REPLACE TABLE files AS SELECT * FROM apfs_scan('/', 'spotlight')")
    count = conn.execute("SELECT COUNT(*) FROM files").fetchone()[0]
    return {"status": "ok", "file_count": count, "refreshed_at": datetime.now().isoformat()}
```

**注意**：自动刷新仅适用于 Spotlight 模式（1-3 秒完成）。fts 模式全盘扫描需 30-120 秒，不建议开启自动刷新。

### 4.4 为什么不做增量更新

- **成本低**：Spotlight 模式重新扫描仅 1-3 秒，全量重建代价可忽略
- **复杂度高**：FSEvents 增量更新需要常驻监听进程，与 DuckDB 扩展的无状态 TableFunction 模型不匹配
- **参考先例**：Windows Everything 也是定期读取 NTFS MFT 索引，不是逐文件实时同步

### 4.5 文件监听下沉到扩展层的可行性分析

> **背景**：当前实时文件监听（fsnotify）在 Go UI 层实现。如果用户不使用 UI，纯 SQL 场景下无法感知文件变化。是否可以将文件监听能力下沉到 C++ 扩展内部？

#### 4.5.1 核心约束

DuckDB 是**嵌入式 OLAP 数据库**，执行模型是 **pull-based、查询驱动**的：

- 所有 TableFunction 都是 `Bind → Init → Scan` 三回调，**被动**等待引擎调用
- **没有** push-based / continuous query / streaming 语义
- **没有** 内置的文件系统监控（inotify/FSEvents/kqueue）
- **没有** 通用的后台定时任务调度器（TaskScheduler 仅服务于查询并行）
- **没有** 扩展卸载回调（`Load` 有，`Unload` 没有）

#### 4.5.2 三种实现方案对比

| 方案 | 原理 | 复杂度 | 可行性 |
|------|------|--------|--------|
| **A. 扩展内启动独立线程** | `Load()` 时 `std::thread` 跑 FSEvents loop | 高 | ⚠️ 可行但问题多 |
| **B. 注册 ExtensionCallback** | `OnConnectionOpened` 时检查变更 | 低 | ✅ 可行，但延迟高 |
| **C. 提供变更检测函数** | `apfs_has_changes()` 标量函数 + `since` 参数 | 低 | ✅ 推荐 |

#### 4.5.3 方案 A：扩展内启动后台线程（不推荐）

```cpp
// 伪代码
static std::thread watch_thread;
static std::atomic<bool> watching{false};

void LoadInternal(ExtensionLoader &loader) {
    // 启动后台 FSEvents 监听线程
    if (!watching.exchange(true)) {
        watch_thread = std::thread([]() {
            // FSEventStreamCreate() → CFRunLoopRun()
            // 回调中更新内存索引
        });
        watch_thread.detach();
    }
}
```

**问题**：

| 问题 | 具体影响 |
|------|---------|
| **数据存哪？** | 后台线程没有事务上下文，不能写 DuckDB 表。只能维护进程内 `std::vector`，重启丢失 |
| **生命周期** | DuckDB 没有 `Unload` 回调，线程无法优雅退出，只能靠进程退出 |
| **并发安全** | 后台线程写 + SQL 查询读 = 需要自己实现锁，DuckDB MVCC 帮不上忙 |
| **资源消耗** | FSEvents 监听全盘需持续占用文件描述符和内存，即使用户只做一次查询 |
| **维护成本** | 代码量翻 3-5 倍，手动管理线程/并发/内存索引 |

**结论**：技术上可行，但违背 DuckDB 无状态设计哲学，代价远超收益。

#### 4.5.4 方案 C：变更检测函数（推荐）

提供两个新能力，让用户在纯 SQL 中自行判断和处理文件变更：

**1. `apfs_has_changes(path, since)` — 标量函数**

```sql
-- 检查目录内是否有文件在指定时间之后被修改
SELECT apfs_has_changes('/Users/max', '2026-03-08 10:00:00');
-- 返回 true/false
```

底层实现：一个轻量 MDQuery 查询 `kMDItemFSContentChangeDate > $time`，Spotlight 索引查询耗时约 **50-200ms**。

**2. `apfs_scan(path, mode, since=...)` — 增量参数**

```sql
-- 只返回指定时间之后有变更的文件
SELECT * FROM apfs_scan('/Users/max', 'spotlight', since='2026-03-08 10:00:00');
```

底层实现：MDQuery 增加时间条件 `kMDItemFSContentChangeDate >= $time`，仅返回增量。

**用户工作流**：

```sql
-- 1. 首次全量建表
CREATE TABLE files AS SELECT * FROM apfs_scan('/Users/max', 'spotlight');

-- 2. 随时检查是否有变更（50-200ms）
SELECT apfs_has_changes('/Users/max', '2026-03-08 10:00:00');

-- 3a. 全量刷新（0.3-1s）
CREATE OR REPLACE TABLE files AS SELECT * FROM apfs_scan('/Users/max', 'spotlight');

-- 3b. 增量合并（更快，只拉增量，10-500ms）
INSERT OR REPLACE INTO files
SELECT * FROM apfs_scan('/Users/max', 'spotlight', since='2026-03-08 10:00:00');
```

**代价评估**：

| 操作 | 耗时 | 代价评估 |
|------|------|---------|
| `apfs_has_changes()` 检查 | 50-200ms | **极低** |
| 全量刷新（子目录） | 0.3-1s | **低** |
| 全量刷新（全盘） | 1-3s | **中** |
| 增量更新（`since` 参数） | 10-500ms | **极低** |
| 纯 SQL，无需额外进程 | — | **零运维成本** |

#### 4.5.5 为什么变更检测函数不用目录 mtime

目录的 `st_mtime` 只反映**该目录自身**的直接子项变更（新增/删除/重命名），**不能递归感知子目录内的变化**：

```
/Users/max/
├── Documents/        ← 目录 mtime 不变
│   └── new_file.txt  ← 新建了这个文件
```

此时 `stat("/Users/max").st_mtime` **不会变**。因此 `apfs_has_changes` 使用 Spotlight 的 `kMDItemFSContentChangeDate` 查询，可递归感知所有子目录变更。

#### 4.5.6 方案对比总结

| 维度 | Go watcher（UI 层） | 后台线程（方案 A） | 变更检测函数（方案 C） |
|------|--------------------|--------------------|----------------------|
| 实时性 | 500ms（FSEvents 推送） | 500ms | 按需查询（50ms-1s） |
| 运维复杂度 | 需要 Go 服务运行 | 高（线程管理） | **零**，纯 SQL |
| 符合 DuckDB 设计 | ✅ 分层清晰 | ❌ 违背无状态设计 | ✅ 完全契合 |
| 资源消耗 | 持续占用 | 持续占用 | 按需，查完释放 |
| 适用场景 | UI 需要实时推送 | — | CLI/脚本/分析场景 |

### 4.6 UI 与插件的关系

#### 4.6.1 架构关系图

```
                     apfs C++ 插件
                     ┌──────────────┐
   buildIndex() ────→│  apfs_scan() │──→ 读文件系统/Spotlight
   refreshDir() ────→│  (fts模式)   │
   /api/scan    ────→│  (任意模式)  │
                     └──────────────┘
                           │
                       扫描结果
                           │
                           ▼
                     files.duckdb          Go fsnotify
                     ┌──────────┐         ┌──────────┐
                     │  files表  │←────────│ watcher  │
                     └──────────┘  INSERT  └──────────┘
                           │       UPDATE
                           │       DELETE
                           ▼
                     /api/search ← SELECT FROM files
                     /api/browse ← SELECT FROM files
```

#### 4.6.2 逐功能调用关系

| API / 功能 | 是否使用 apfs 插件 | 具体方式 |
|------------|:------------------:|---------|
| **`buildIndex()`** 全量建索引 | ✅ **用了** | `apfs_scan(dir, 'fts')` 扫描 → 写入 `files.duckdb` |
| **`refreshDir()`** 刷新目录 | ✅ **用了** | `apfs_scan(dir, 'fts')` → DELETE旧 + INSERT新 |
| **`/api/scan`** 实时扫描 | ✅ **用了** | `apfs_scan(path, mode)` 内存直查，不走数据库 |
| **`/api/search`** 搜索 | ❌ 不用 | `SELECT FROM files WHERE ILIKE` 查持久化表 |
| **`/api/browse`** 浏览 | ❌ 不用 | `SELECT FROM files ORDER BY` 查持久化表 |
| **`/api/stats`** 统计 | ❌ 不用 | 读 Go 内存变量 |
| **`watcher.go`** 增量更新 | ❌ 不用 | Go `fsnotify` → 自己拼 INSERT/UPDATE SQL |
| **`/api/files`** 删除 | ❌ 不用 | `DELETE FROM files WHERE path = ...` |

**总结**：UI 使用插件来**批量采集数据**，但**查询数据**和**增量更新**不走插件。

#### 4.6.3 各场景的最优方案

| 场景 | 当前方案 | 用插件替代？ | 原因 |
|------|---------|:-----------:|------|
| **数据采集** | `apfs_scan('dir', 'fts')` | ✅ 已在用 | 插件高效扫描目录树 |
| **数据查询** | `SELECT FROM files WHERE ILIKE` | ❌ 不该替代 | 查预建表 **1-5ms** vs 实时扫描 **300ms-3s** |
| **增量更新** | `fsnotify` → INSERT/UPDATE | ❌ 不该替代 | 实时推送、单文件粒度、无需启动子进程 |
| **实时扫描** | `apfs_scan(path, mode)` | ✅ 已在用 | 用户要求实时看最新数据 |
| **目录刷新** | `refreshDir()` 全量重扫 | ⬜ 可优化 | 加 `since` 参数后可增量刷新，从秒级降到毫秒级 |

**数据查询不应使用插件替代的原因**：

```
预建索引表查询：SELECT FROM files WHERE name ILIKE '%keyword%'  →  1-5ms
插件实时扫描：  SELECT FROM apfs_scan(...) WHERE name ILIKE ... →  300ms-3s
```

预建索引快 100-1000 倍，这正是索引存在的意义。

**增量更新不应使用插件替代的原因**：

watcher.go 通过 `fsnotify` 监听到文件变更后，直接用 Go 构造 `INSERT/UPDATE` SQL，单文件粒度、毫秒级响应。如果改为调用 `apfs_scan`，每次需要启动一个 DuckDB CLI 子进程（0.09s/次），反而更慢。

#### 4.6.4 新增变更检测函数对 UI 的影响

**`apfs_has_changes()` 和 `apfs_scan(since=...)` 不会影响 UI**，原因：

1. 新函数是纯只读的，读文件系统和 Spotlight 索引，不碰 `files.duckdb` 数据库文件
2. UI 有自己独立的数据路径（`fsnotify` + 持久化表），不需要这两个函数
3. 两者的目标用户不同：新函数面向纯 SQL/CLI 用户，UI 面向浏览器用户

| | UI 方案 | SQL 函数方案 |
|--|---------|-------------|
| 目标用户 | 浏览器 UI 用户 | 纯 SQL / CLI 用户 |
| 数据存储 | `~/.apfs-scanner/files.duckdb` | 用户自己的数据库或内存 |
| 更新机制 | fsnotify 推送 → INSERT/UPDATE | 手动调用 `apfs_has_changes` |
| 数据库连接 | `exec.Command(duckdb, files.duckdb)` | 用户自己的 DuckDB 实例 |

**可选优化**：UI 的 `refreshDir()` 未来可利用 `since` 参数实现增量刷新，从全量重扫（秒级）降到增量更新（毫秒级），但这是可选优化，不影响现有功能。

### 4.7 文件删除同步

#### 问题：数据库中的文件在磁盘上已被删除，如何同步？

#### 当前方案：全量重建（Drop + Rebuild）

```
用户点击"刷新索引" / 自动刷新触发
        │
        ▼
DROP TABLE IF EXISTS files;
CREATE TABLE files (...);
INSERT INTO files SELECT * FROM apfs_scan(dir1, 'fts');
INSERT INTO files SELECT * FROM apfs_scan(dir2, 'fts');
...（逐目录扫描）
        │
        ▼
数据库中只包含当前磁盘上实际存在的文件
（已删除的文件自然不会出现在新扫描结果中）
```

**原理**：每次刷新时，`buildIndex()` 先 `DROP TABLE IF EXISTS files`，再通过 `apfs_scan` 重新遍历所有目录。因为 `apfs_scan` 的 fts 模式使用 `fts_read()` 物理遍历目录树，只有磁盘上实际存在的文件才会被返回。删除的文件不会被扫描到，因此全量重建后数据库自动与磁盘保持一致。

**优点**：
- 实现简单，无需追踪变更
- 保证数据一致性——数据库是磁盘当前状态的精确快照
- 不需要额外的元数据（如 inode、FSEvents stream ID）

**缺点**：
- 重建期间旧数据被删除，有短暂的"空白窗口"
- 扫描 248 万文件约需 2-5 分钟（取决于磁盘速度）

#### 备选方案对比

| 方案 | 原理 | 优点 | 缺点 | 适用场景 |
|------|------|------|------|---------|
| **全量重建（当前）** | DROP + 重新扫描 | 简单可靠，100% 一致 | 重建期间有空白窗口，耗时 2-5 min | 低频刷新（手动触发） |
| **增量对比删除** | 扫描后与旧数据 EXCEPT 比较，删除差集 | 无空白窗口 | 需要两份数据在内存中对比，逻辑复杂 | 对连续性要求高 |
| **FSEvents 监听** | macOS 文件系统事件回调 | 实时感知删除 | 需要常驻后台进程，与无状态 TableFunction 模型冲突 | 实时同步场景 |
| **标记过期 + 懒清理** | 给记录加 `last_seen` 时间戳，定期清理过期记录 | 无空白窗口 | 需要额外列，查询需要过滤，清理逻辑复杂 | 大规模索引 |

#### 未来优化方向：增量重建（无空白窗口）

当前全量重建的主要问题是 DROP TABLE 后到重建完成之间，用户搜索会返回空结果。可以优化为：

```sql
-- 1. 扫描到临时表
CREATE TABLE files_new AS SELECT * FROM apfs_scan(dir, 'fts');

-- 2. 原子替换（瞬间完成）
ALTER TABLE files RENAME TO files_old;
ALTER TABLE files_new RENAME TO files;
DROP TABLE files_old;
```

这样用户在重建期间仍可查询旧数据，替换瞬间完成。该优化作为后续改进方向。

### 4.8 排序和过滤

**完全交给 DuckDB SQL 引擎处理**，扩展本身不实现排序/过滤逻辑。

```sql
-- 按文件大小降序
SELECT * FROM files ORDER BY size DESC;

-- 按大小过滤 + 类型过滤（>100MB 的视频文件）
SELECT * FROM files
WHERE file_type = 'file'
  AND extension IN ('mp4', 'mkv', 'avi')
  AND size > 100 * 1024 * 1024
ORDER BY size DESC;

-- 聚合分析：各扩展名占用空间 TOP 20
SELECT extension, COUNT(*) as cnt,
       SUM(size) / 1024 / 1024 / 1024 as total_gb
FROM files
GROUP BY extension
ORDER BY total_gb DESC
LIMIT 20;

-- 找重复文件名
SELECT name, COUNT(*) as cnt
FROM files
WHERE file_type = 'file'
GROUP BY name
HAVING cnt > 1
ORDER BY cnt DESC;
```

在 DuckDB CLI 中直接使用 `ORDER BY`、`WHERE` 等标准 SQL 子句即可。Web UI（如使用）则将用户操作翻译为对应 SQL 执行。

## 5. Table Function 设计

### 5.1 apfs_scan(path, mode)

全量扫描函数，递归获取指定目录下所有文件的元数据。

**参数**：

| 参数 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| path | VARCHAR | `'/'` | 扫描起始目录 |
| mode | VARCHAR | `'spotlight'` | 扫描模式：`'spotlight'`（Spotlight 索引）或 `'fts'`（POSIX fts 遍历） |

**示例**：

```sql
-- 使用 Spotlight 扫描全盘（推荐，秒级）
SELECT * FROM apfs_scan('/', 'spotlight');

-- 使用 fts 扫描指定目录
SELECT * FROM apfs_scan('/Users/max/Documents', 'fts');

-- 扫描并存入表供后续分析
CREATE TABLE files AS SELECT * FROM apfs_scan('/');
```

**内部实现**：

- `mode = 'spotlight'`：调用 `MDQueryCreate("kMDItemFSName == '*'")` 配合 `kMDQueryScopeHome`/`kMDQueryScopeComputer`，通过 `MDQueryExecute` 获取所有已索引文件，提取 `kMDItemPath`、`kMDItemFSName`、`kMDItemFSSize`、`kMDItemContentModificationDate` 等属性
- `mode = 'fts'`：调用 `fts_open()` 以 `FTS_PHYSICAL | FTS_NOCHDIR` 模式打开目录，循环 `fts_read()` 获取 `FTSENT` 结构，从 `fts_statp` 提取 `struct stat` 信息

### 5.2 apfs_search(keyword)

快速文件名搜索函数，走 Spotlight 索引实现毫秒级响应。

**参数**：

| 参数 | 类型 | 说明 |
|------|------|------|
| keyword | VARCHAR | 文件名搜索关键词（支持通配符 `*`） |

**示例**：

```sql
-- 搜索包含 "report" 的文件
SELECT * FROM apfs_search('report');

-- 搜索 PDF 文件
SELECT * FROM apfs_search('*.pdf');

-- 搜索 + 条件过滤 + 排序
SELECT * FROM apfs_search('config')
WHERE size > 1024
ORDER BY modified_at DESC
LIMIT 50;
```

**内部实现**：

调用 `MDQueryCreate("kMDItemFSName == '*keyword*'wc")`，执行 Spotlight 查询，返回匹配文件列表。

### 5.3 apfs_image(image_path) — Phase 2

APFS 磁盘镜像离线解析函数，直接读取 APFS 格式的镜像文件，解析其内部文件系统结构，**无需挂载**即可通过 SQL 查询镜像中的所有文件元数据。

> **开发阶段**：Phase 2，设计已完成，待 Phase 1 文件系统扫描功能完成后开发。

**参数**：

| 参数 | 类型 | 说明 |
|------|------|------|
| image_path | VARCHAR | APFS 镜像文件路径（支持 `.dmg`、`.sparseimage`、raw image） |
| volume | VARCHAR（可选） | 卷宗名称或索引，多卷宗镜像时指定要解析的卷（默认第一个） |

**支持的镜像格式**：

| 格式 | 扩展名 | 说明 |
|------|--------|------|
| Apple Disk Image | `.dmg` | macOS 原生镜像格式，需先解析 DMG 封装层（UDIF/ULFO） |
| Sparse Image | `.sparseimage` | macOS 稀疏镜像格式 |
| Raw Image | `.img`, `.raw`, `.dd` | 直接 dd 或取证工具导出的原始磁盘/分区镜像 |
| Sparse Bundle | `.sparsebundle` | macOS 稀疏包格式（由多个 band 文件组成） |

**示例**：

```sql
-- 解析 DMG 镜像
SELECT * FROM apfs_image('/path/to/backup.dmg');

-- 解析 raw 镜像，指定卷宗
SELECT * FROM apfs_image('/path/to/disk.raw', volume := 'Macintosh HD - Data');

-- 取证分析：查找镜像中的大文件
SELECT path, name, size/1024/1024 as mb, modified_at
FROM apfs_image('/evidence/suspect_disk.dd')
WHERE size > 50 * 1024 * 1024
ORDER BY size DESC;

-- 对比两个时间点的镜像快照
SELECT
    COALESCE(a.path, b.path) as file_path,
    a.size as size_before,
    b.size as size_after,
    CASE
        WHEN a.path IS NULL THEN 'ADDED'
        WHEN b.path IS NULL THEN 'DELETED'
        WHEN a.size != b.size THEN 'MODIFIED'
    END as change_type
FROM apfs_image('/backup/day1.dmg') a
FULL OUTER JOIN apfs_image('/backup/day2.dmg') b ON a.path = b.path
WHERE a.size != b.size OR a.path IS NULL OR b.path IS NULL;
```

**APFS 镜像内部结构**：

```
┌─────────────────────────────────────────────────────────────────────┐
│ APFS 镜像文件                                                       │
│                                                                      │
│  ┌───────────────────────────────────────────────────────────────┐  │
│  │ Container (NX Superblock)                                     │  │
│  │  - Magic: 'NXSB'                                             │  │
│  │  - Block Size (通常 4096)                                     │  │
│  │  - Container Object Map → 物理地址映射                        │  │
│  │                                                               │  │
│  │  ┌────────────────────────┐  ┌────────────────────────┐     │  │
│  │  │ Volume 0               │  │ Volume 1               │     │  │
│  │  │ (APFS Superblock)      │  │ (APFS Superblock)      │     │  │
│  │  │  - Volume Name          │  │  - Volume Name          │     │  │
│  │  │  - Volume Object Map    │  │  - ...                  │     │  │
│  │  │                         │  │                         │     │  │
│  │  │  ┌───────────────────┐ │  │                         │     │  │
│  │  │  │ File System Tree  │ │  │                         │     │  │
│  │  │  │ (B-Tree)          │ │  │                         │     │  │
│  │  │  │                   │ │  │                         │     │  │
│  │  │  │ Root Dir (inode 2)│ │  │                         │     │  │
│  │  │  │  ├── file_a.txt   │ │  │                         │     │  │
│  │  │  │  ├── dir_b/       │ │  │                         │     │  │
│  │  │  │  │   └── file_c   │ │  │                         │     │  │
│  │  │  │  └── ...          │ │  │                         │     │  │
│  │  │  └───────────────────┘ │  │                         │     │  │
│  │  └────────────────────────┘  └────────────────────────┘     │  │
│  └───────────────────────────────────────────────────────────────┘  │
└─────────────────────────────────────────────────────────────────────┘
```

**解析流程**：

1. **打开镜像文件**：读取文件头判断格式（DMG UDIF trailer / raw APFS NX magic）
2. **解析 Container**：读取 NX Superblock（offset 0，magic `NXSB`），获取 block size、container object map
3. **定位 Volume**：通过 Container Object Map 找到各 Volume 的 APFS Superblock（magic `APSB`）
4. **解析 File System B-Tree**：从 Volume 的 root fs tree 开始，遍历 B-Tree 节点
5. **提取文件元数据**：从 inode records 和 dentry records 中提取文件名、大小、时间戳、权限等
6. **批量填充 DataChunk**：每 2048 条记录填充一个 DataChunk

**关键技术挑战**：

| 挑战 | 解决方案 |
|------|---------|
| DMG 格式解封装 | 解析 UDIF trailer（koly block），处理 zlib/bz2/lzfse 压缩的数据块 |
| APFS Container 解析 | 实现 NX Superblock、Object Map B-Tree 解析 |
| B-Tree 遍历 | 实现 APFS 的 Object ID → Physical Address 映射，遍历 FS Tree |
| 加密卷 | Phase 2 初期不支持加密卷，遇到加密卷返回错误提示 |
| 大镜像文件 | 使用 mmap 或按需读取，不将整个镜像加载到内存 |
| APFS 快照 | 后续可扩展支持通过 snapshot xid 读取历史快照 |

**参考资源**：

- [Apple APFS Reference](https://developer.apple.com/support/downloads/Apple-File-System-Reference.pdf) — Apple 官方 APFS 格式规范
- [libapfs](https://github.com/libyal/libfsapfs) — 开源 APFS 解析库（C 实现，可参考）
- [apfs-fuse](https://github.com/sgan81/apfs-fuse) — APFS FUSE 实现（C++ 实现，可参考解析逻辑）

### 5.4 返回列 Schema（三个函数共用）

| # | 列名 | DuckDB 类型 | 说明 | 来源 (fts) | 来源 (Spotlight) | 来源 (apfs_image) |
|---|------|------------|------|-----------|-----------------|------------------|
| 1 | path | VARCHAR | 完整文件路径 | `fts_path` + `fts_name` | `kMDItemPath` | B-Tree dentry 路径拼接 |
| 2 | name | VARCHAR | 文件名 | `fts_name` | `kMDItemFSName` | dentry record name |
| 3 | extension | VARCHAR | 扩展名（不含 `.`） | 从文件名解析 | 从文件名解析 | 从文件名解析 |
| 4 | size | BIGINT | 文件大小（字节） | `st_size` | `kMDItemFSSize` | inode `dstream.size` |
| 5 | file_type | VARCHAR | `file`/`directory`/`symlink`/`other` | `st_mode` | `kMDItemContentTypeTree` | inode `mode` |
| 6 | modified_at | TIMESTAMP | 最后修改时间 | `st_mtime` | `kMDItemContentModificationDate` | inode `modify_time` |
| 7 | created_at | TIMESTAMP | 创建时间 | `st_birthtime` | `kMDItemContentCreationDate` | inode `create_time` |
| 8 | accessed_at | TIMESTAMP | 最后访问时间 | `st_atime` | `kMDItemLastUsedDate` | inode `access_time` |
| 9 | permissions | VARCHAR | 权限字符串 (如 `rwxr-xr-x`) | `st_mode` | 不可用，返回 NULL | inode `mode` |
| 10 | owner | VARCHAR | 所有者用户名 | `st_uid` → `getpwuid` | 不可用，返回 NULL | inode `owner`（UID，无法解析为用户名） |
| 11 | depth | INTEGER | 相对扫描根目录的深度 | `fts_level` | 从路径计算 | 从路径层级计算 |

> **注意**：Spotlight 模式下 `permissions` 和 `owner` 列返回 NULL，因为 Spotlight 索引不存储这些信息。如需这些字段，请使用 `fts` 模式。`apfs_image` 模式下 `owner` 仅返回 UID 数字字符串，因为镜像中无法查找用户名映射。

## 6. DuckDB 扩展集成

### 6.1 扩展类定义

```cpp
// apfs_extension.hpp
#pragma once
#include "duckdb.hpp"

namespace duckdb {

class ApfsExtension : public Extension {
public:
    void Load(ExtensionLoader &loader) override;
    std::string Name() override;
    std::string Version() const override;
};

} // namespace duckdb
```

### 6.2 函数注册流程

```cpp
void ApfsExtension::Load(ExtensionLoader &loader) {
    // 1. 创建 apfs_scan TableFunction
    TableFunction scan_func("apfs_scan", {LogicalType::VARCHAR, LogicalType::VARCHAR},
                            ApfsScanFunction, ApfsScanBind, ApfsScanInit);
    scan_func.named_parameters["path"] = LogicalType::VARCHAR;
    scan_func.named_parameters["mode"] = LogicalType::VARCHAR;
    loader.RegisterFunction(scan_func);

    // 2. 创建 apfs_search TableFunction
    TableFunction search_func("apfs_search", {LogicalType::VARCHAR},
                              ApfsSearchFunction, ApfsSearchBind, ApfsSearchInit);
    loader.RegisterFunction(search_func);

    // 3. 创建 apfs_image TableFunction (Phase 2)
    TableFunction image_func("apfs_image", {LogicalType::VARCHAR},
                             ApfsImageFunction, ApfsImageBind, ApfsImageInit);
    image_func.named_parameters["volume"] = LogicalType::VARCHAR;
    loader.RegisterFunction(image_func);
}
```

### 6.3 DataChunk 填充模式

每次 Scan 回调填充最多 `STANDARD_VECTOR_SIZE`（2048）行，与 DuckDB 向量化执行引擎对齐：

```cpp
void ApfsScanFunction(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
    auto &state = data_p.global_state->Cast<ApfsScanGlobalState>();
    idx_t count = 0;

    while (count < STANDARD_VECTOR_SIZE) {
        FTSENT *entry = fts_read(state.fts_handle);
        if (!entry) break;
        if (entry->fts_info == FTS_ERR) continue; // 跳过错误

        // 填充各列
        FlatVector::GetData<string_t>(output.data[0])[count] = StringVector::AddString(...); // path
        FlatVector::GetData<string_t>(output.data[1])[count] = StringVector::AddString(...); // name
        // ... 其余列
        count++;
    }

    output.SetCardinality(count);
}
```

### 6.4 CMake 集成

```cmake
# extension/apfs/CMakeLists.txt
cmake_minimum_required(VERSION 3.5)
set(EXTENSION_NAME apfs)
set(EXTENSION_SOURCES apfs_extension.cpp apfs_fts_scanner.cpp apfs_spotlight_scanner.cpp)

build_static_extension(${TARGET_NAME} ${EXTENSION_SOURCES})
build_loadable_extension(${TARGET_NAME} "" ${EXTENSION_SOURCES})

if(APPLE)
    target_link_libraries(${EXTENSION_NAME}_loadable_extension
        "-framework CoreFoundation"
        "-framework CoreServices")
endif()
```

```cmake
# extension/extension_config_local.cmake
duckdb_extension_load(apfs)
```

## 7. macOS 权限模型

### 7.1 TCC (Transparency, Consent, and Control)

macOS 通过 TCC 机制保护用户隐私目录。权限数据存储在：

| 数据库 | 位置 | 用途 |
|--------|------|------|
| 用户级 | `~/Library/Application Support/com.apple.TCC/TCC.db` | 用户授权的权限 |
| 系统级 | `/Library/Application Support/com.apple.TCC/TCC.db` | 系统级权限（需关闭 SIP 修改） |

### 7.2 TCC 保护的目录

以下目录在没有 Full Disk Access 权限时，`fts` 遍历会被拒绝：

- `~/Desktop`、`~/Documents`、`~/Downloads`
- `~/Library/Mail`、`~/Library/Messages`、`~/Library/Safari`
- 外接设备和网络卷
- 其他 App 的沙盒容器目录

### 7.3 各模式权限需求

| 使用模式 | 权限需求 | 说明 |
|---------|---------|------|
| `apfs_search('keyword')` | **无需额外权限** | Spotlight 查询只返回用户有权访问的文件 |
| `apfs_scan('/', 'spotlight')` | **无需额外权限** | 同上，Spotlight 自动过滤无权限文件 |
| `apfs_scan('/', 'fts')` | **需要 Full Disk Access** | 遍历受保护目录需要显式授权 |
| Web UI 使用 | **无需权限** | 通过后端间接调用，权限取决于后端进程 |

### 7.4 授权步骤

1. 打开 **系统设置 → 隐私与安全性 → 完全磁盘访问权限**
2. 点击 `+`，添加 **终端.app**（或 iTerm2 / VS Code Terminal）
3. 如果通过 Python 运行后端，添加 **Python 解释器路径**
4. 重启终端生效

> SIP (System Integrity Protection) **无需关闭**。SIP 保护的系统目录（如 `/System`、`/usr`）对文件分析价值不大。

## 8. 错误处理策略

| 场景 | 处理方式 |
|------|---------|
| fts 遍历遇到权限拒绝 (`EACCES`) | 记录跳过的目录路径，继续扫描其余文件 |
| fts 遇到符号链接循环 | `FTS_PHYSICAL` 模式不跟随符号链接，`FTS_LOGICAL` 模式下 fts 自动检测并标记 `FTS_DC` |
| Spotlight 服务不可用 | 返回友好错误信息，建议用户检查 Spotlight 设置或切换到 fts 模式 |
| Spotlight 索引不完整 | 正常返回已索引文件，CLI 输出 WARNING 提示"部分目录可能未被索引" |
| DuckDB 查询被取消 (Ctrl+C) | 在每个 DataChunk 循环结束时检查中断信号，优雅退出 |
| 文件在扫描过程中被删除 | stat 失败时跳过该条目，不中断扫描 |

## 9. 性能分析

### 9.1 扫描性能

| 指标 | Spotlight 模式 | fts 模式 |
|------|---------------|----------|
| 全盘扫描时间 (200万文件) | **1-3 秒** | 30-120 秒 |
| 内存占用 (100万文件) | ~200-500 MB | ~200-500 MB |
| 存表后查询延迟 | **< 100ms** | **< 100ms** |
| 实时搜索延迟 | **< 1s** | N/A (不支持) |
| 支持取消 | 是 | 是 |

> 存入 DuckDB 表后，排序、过滤、聚合等操作均在毫秒级完成，不受扫描模式影响。DuckDB 的 Buffer Manager 会自动处理超过内存的大结果集。

### 9.2 Debug vs Release 构建性能差异

**结论：Web UI 必须使用 Release 版 DuckDB CLI，Debug 版慢 40-80 倍，这是最大的性能瓶颈。**

#### 实测数据（248 万行，183MB 数据库）

| 操作 | Debug (554MB) | Release (100MB) | 加速比 |
|------|-------|---------|--------|
| 进程启动 (`SELECT 1`) | 0.96s | 0.09s | **10x** |
| `name ILIKE '%test%'` COUNT | 4.8s | 0.12s | **40x** |
| `name + path ILIKE '%test%'` COUNT | 31.2s | 0.53s | **59x** |
| `SELECT * LIMIT 100` (name only) | 0.8s | 0.06s | **13x** |
| HTTP search 端到端 | 13.4s | 0.26s | **52x** |

#### 为什么 Debug 比 Release 慢这么多？

C++ 项目的 Debug 和 Release 构建在**编译器优化级别**和**运行时检查**上有根本性差异：

**1. 编译器优化级别差异**

```
Debug:   -O0 (完全不优化)
Release: -O2 / -O3 (激进优化)
```

`-O0` 意味着编译器**逐行翻译**代码，不做任何优化。而 `-O2`/`-O3` 会做大量优化：

| 优化技术 | Debug (-O0) | Release (-O2/-O3) | 影响 |
|----------|-------------|-------------------|------|
| **函数内联** | 不内联，每次调用都有 call/ret 指令 | 小函数直接展开到调用点 | DuckDB 大量使用模板和小函数，内联消除了海量函数调用开销 |
| **循环优化** | 无 | 循环展开(unrolling)、向量化(SIMD)、循环不变量外提 | ILIKE 扫描 248 万行是纯循环，优化效果巨大 |
| **寄存器分配** | 频繁使用内存 | 尽量使用 CPU 寄存器 | 寄存器访问比内存快 100 倍 |
| **死代码消除** | 保留所有代码 | 删除不可达代码 | 减少指令缓存压力 |
| **常量折叠/传播** | 不做 | 编译期计算常量表达式 | 减少运行时计算 |
| **尾调用优化** | 不做 | 递归转循环 | B-Tree 遍历等递归场景受益 |
| **自动向量化 (SIMD)** | 不做 | 使用 SSE/AVX 指令并行处理 | 字符串比较可 16/32 字节并行 |

**2. DuckDB 内部断言（D_ASSERT）**

DuckDB 源码中大量使用 `D_ASSERT()` 宏进行内部一致性检查：

```cpp
// 在 Debug 模式下，D_ASSERT 展开为完整的断言检查
#ifdef DEBUG
#define D_ASSERT(condition) assert(condition)  // 每次都执行条件检查
#else
#define D_ASSERT(condition)                     // Release 中完全消失，零开销
#endif
```

DuckDB 的向量化执行引擎在每次数据操作时都有断言检查（如 `D_ASSERT(index < STANDARD_VECTOR_SIZE)`）。248 万行 × 每行多次断言 = **数千万次无效检查**。Release 中这些全部消失。

**3. 二进制体积与 CPU 缓存**

| 指标 | Debug | Release |
|------|-------|---------|
| 二进制大小 | **554 MB** | **100 MB** |
| 包含调试符号 | 是（DWARF） | 否 |
| 函数是否内联 | 否 | 是 |

Debug 的 554MB 二进制中包含完整的 DWARF 调试符号（变量名、行号映射等），加上未内联的函数体，导致：
- **指令缓存 (I-Cache) 命中率低**：函数分散在巨大的二进制中，CPU L1/L2 缓存频繁 miss
- **分支预测准确率低**：未优化的代码有更多不必要的分支
- **内存映射慢**：进程启动时需要映射 554MB 二进制到虚拟内存

**4. 具体到 ILIKE 搜索的影响**

`ILIKE '%test%'` 在 DuckDB 内部的执行路径：

```
对每一行 (248万次循环):
  1. 从列式存储读取字符串 → Release: SIMD 批量读取; Debug: 逐个读取
  2. 转换为小写 (case-insensitive) → Release: SIMD 并行转换; Debug: 逐字符转换
  3. 子串匹配 (KMP/Boyer-Moore) → Release: 内联 + 向量化; Debug: 函数调用 + 逐字节
  4. D_ASSERT 检查 × 多次 → Release: 零开销; Debug: 每次都检查
  5. 结果写入向量 → Release: 批量写入; Debug: 逐个写入 + 断言
```

单列 `name`（平均 18 字符）扫描：Release 0.12s → Debug 4.8s (40x)
双列 `name + path`（path 平均 107 字符）扫描：Release 0.53s → Debug 31.2s (59x)

path 列更长，所以 Debug 下字符串操作的开销放大更严重。

#### Go 服务自动选择策略

```go
// main.go: tryBuildPaths() — 优先选择 release
builds := []string{"release", "debug"}  // release 优先！

// 完整查找顺序：
// 1. 项目内 build/release/duckdb
// 2. 项目内 build/debug/duckdb
// 3. ~/.duckdb/cli/latest/duckdb (DuckDB CLI 安装器)
// 4. PATH 中的 duckdb (如 brew install duckdb)
```

**重要提醒**：开发调试 C++ 扩展代码时使用 `make debug`，但运行 Web UI 服务时**始终指向 release 版**或系统安装的 DuckDB。

### 9.3 Web UI 搜索性能优化

当前 Web UI 的搜索架构：

```
浏览器 → HTTP → Go 服务 → fork duckdb CLI 进程 → 读取 .duckdb 文件 → ILIKE 全表扫描
```

每次搜索请求 = fork 一个新 `duckdb` 进程 → 启动 → 打开数据库 → 执行查询 → JSON 输出 → 进程退出。

#### 已实施的优化

| 优化 | 原理 | 效果 |
|------|------|------|
| **使用 Release DuckDB** | 消除 Debug 断言和无优化代码 | 40-80x 加速（最大瓶颈） |
| **单列搜索** | 默认只搜 `name` 列，含 `/` 时才搜 `path` | 0.12s vs 0.53s (4x) |
| **跳过慢 COUNT** | 搜索超过 5s 时不做 COUNT 查询 | 避免双倍超时 |

#### 可选的进一步优化（按效果排序）

| 优化 | 原理 | 预计效果 | 复杂度 |
|------|------|---------|--------|
| **go-duckdb 进程内调用** | 消除 fork 进程开销（0.09s/次） | 搜索从 0.26s → ~0.15s | 高（需 CGo） |
| **FTS 全文搜索索引** | 倒排索引替代 ILIKE 全表扫描 | 搜索降到 ~10ms | 中（需建索引） |
| **连接池/常驻进程** | 用一个 duckdb CLI 子进程接受多次查询 | 消除重复启动开销 | 中 |
| **列存索引 (ART/Zonemap)** | DuckDB 自带的 min-max 索引 | 对 ILIKE 无效 | 低 |

当前 Release + 单列搜索已达到 0.1-0.5s 的响应速度，用户体验良好，暂不需要进一步优化。

## 10. 目录结构

```
duckdb/
│
├── extension/
│   ├── apfs/                              # ===== 核心：DuckDB C++ 扩展 =====
│   │   ├── CMakeLists.txt                 # 构建配置
│   │   ├── include/
│   │   │   └── apfs_extension.hpp         # 扩展类头文件
│   │   ├── apfs_extension.cpp             # 扩展入口 + 函数注册
│   │   ├── apfs_fts_scanner.hpp           # fts 扫描器头文件
│   │   ├── apfs_fts_scanner.cpp           # fts 扫描器实现
│   │   ├── apfs_spotlight_scanner.hpp     # Spotlight 扫描器头文件
│   │   ├── apfs_spotlight_scanner.cpp     # Spotlight 扫描器实现
│   │   ├── apfs_image_parser.hpp          # [Phase 2] APFS 镜像解析器头文件
│   │   └── apfs_image_parser.cpp          # [Phase 2] APFS 镜像解析器实现
│   └── extension_config_local.cmake       # 本地扩展注册
│
├── test/sql/apfs/                         # ===== 自动化测试（sqllogictest） =====
│   ├── test_apfs_load.test                # 扩展加载和函数注册
│   ├── test_apfs_scan_fts.test            # fts 模式扫描功能
│   ├── test_apfs_scan_spotlight.test      # spotlight 模式扫描功能
│   ├── test_apfs_search.test              # 关键词搜索功能
│   ├── test_apfs_errors.test              # 错误处理
│   └── test_apfs_sql_integration.test     # SQL 分析集成
│
└── apfs/                                  # ===== 独立辅助：文档 + Web UI =====
    ├── docs/                              # 项目文档
    │   ├── README.md                      # 项目总览
    │   ├── design.md                      # 技术设计（本文档）
    │   └── build-guide.md                 # 构建指南
    └── ui/                                # 独立的 Web UI 项目（不是插件的一部分）
        ├── server.py                      # FastAPI 后端（加载 apfs 扩展提供 HTTP API）
        ├── index.html                     # Web UI 搜索界面
        └── requirements.txt               # Python 依赖
```

> **注意**：`extension/apfs/` 是 DuckDB 扩展代码，随 DuckDB 一起编译。`apfs/ui/` 是独立的 Web 项目，依赖已编译好的 DuckDB + apfs 扩展，但**不参与扩展编译**，两者没有代码依赖关系。

## 11. 技术栈总览

### 核心扩展（独立运行，无外部依赖）

| 组件 | 技术选型 | 版本要求 |
|------|---------|---------|
| DuckDB 扩展 | C++11, Extension Framework | DuckDB main 分支 |
| 全量扫描 (精确) | POSIX fts(3) | macOS 10.0+ |
| 快速扫描 (索引) | CoreFoundation MDQuery API | macOS 10.4+ |
| APFS 镜像解析 (Phase 2) | 自实现 APFS 解析器（参考 Apple APFS Reference） | 跨平台 |
| 构建系统 | CMake | 3.5+ |

### 可选 Web UI（独立项目）

| 组件 | 技术选型 | 版本要求 |
|------|---------|---------|
| 后端服务 | Python 3, FastAPI, uvicorn | Python 3.8+ |
| DuckDB 绑定 | duckdb Python package | 最新版 |
| 前端 | HTML5 + Tailwind CSS + Vanilla JS | 现代浏览器 |

## 12. Web UI 数据流（可选，独立于插件）

Web UI 是一个独立项目，通过 DuckDB Python API 加载 apfs 扩展，为用户提供浏览器搜索界面。

```
用户输入搜索关键词
        │
        ▼
Web UI (index.html)
        │  debounce 300ms
        ▼
GET /api/search?q=keyword&type=file&sort=size&order=desc&limit=100
        │
        ▼
FastAPI (server.py)
        │  构建 SQL：
        │  SELECT * FROM apfs_search('keyword')
        │  WHERE file_type = 'file'
        │  ORDER BY size DESC LIMIT 100
        ▼
DuckDB (In-Memory)
        │  执行 apfs_search TableFunction
        │  → Spotlight MDQuery
        ▼
JSON Response → 前端渲染结果表格
```

## 13. 测试策略

### 13.1 测试框架

使用 DuckDB 原生的 **sqllogictest** 测试框架，测试文件为 `.test` 格式，放置在 `test/sql/apfs/` 目录下。运行时由 DuckDB 的 `unittest` 测试运行器自动发现和执行。

**运行方式**：

```bash
# 编译 debug 版本
make debug

# 运行全部 apfs 测试
build/debug/test/unittest "test/sql/apfs/*"

# 运行单个测试文件
build/debug/test/unittest "test/sql/apfs/test_apfs_scan_fts.test"

# 运行全部测试（包括其他扩展）
make unittest
```

### 13.2 测试用例设计

#### 测试分层

| 层级 | 文件 | 覆盖内容 |
|------|------|---------|
| **扩展加载** | `test_apfs_load.test` | 扩展能正确加载、函数已注册、基本可调用 |
| **fts 扫描器** | `test_apfs_scan_fts.test` | fts 模式扫描指定目录、返回列正确、深度限制、空目录、权限错误处理 |
| **Spotlight 扫描器** | `test_apfs_scan_spotlight.test` | spotlight 模式扫描、返回列 schema 正确 |
| **apfs_search** | `test_apfs_search.test` | 关键词搜索、结果包含正确列、空关键词处理 |
| **错误处理** | `test_apfs_errors.test` | 无效路径、无效模式、参数类型错误 |
| **SQL 分析集成** | `test_apfs_sql_integration.test` | 存表后 GROUP BY/ORDER BY/WHERE 等分析查询正确性 |

#### 测试数据策略

测试不依赖系统全盘数据，而是使用**已知的固定目录**作为测试输入：

1. **`__TEST_DIR__`**：DuckDB sqllogictest 运行器提供的临时目录，每次测试自动创建和清理
2. 测试前先用 SQL 在 `__TEST_DIR__` 下创建已知的文件结构，再用 `apfs_scan` 扫描验证
3. 对于 Spotlight 测试，扫描 DuckDB 源码目录自身（已知存在 `CMakeLists.txt` 等文件）

### 13.3 测试文件列表

```
test/sql/apfs/
├── test_apfs_load.test                # 扩展加载和函数注册
├── test_apfs_scan_fts.test            # fts 模式扫描功能
├── test_apfs_scan_spotlight.test      # spotlight 模式扫描功能
├── test_apfs_search.test              # 关键词搜索功能
├── test_apfs_errors.test              # 错误处理
└── test_apfs_sql_integration.test     # SQL 分析集成
```

### 13.4 验证流程（开发循环）

```
编写/修改 C++ 代码
       │
       ▼
  make debug                    ← 编译
       │
       ▼
  build/debug/test/unittest     ← 运行测试
  "test/sql/apfs/*"
       │
       ├── PASS → 继续开发下一个功能
       │
       └── FAIL → 查看失败输出，修复代码，重新编译运行
```

每完成一个功能模块（fts 扫描器、Spotlight 扫描器等），必须**先通过对应的测试用例**再进入下一个模块开发。

## 14. 后续扩展方向（不在当前 Scope 内）

### Phase 1.5 已设计（变更检测）
- **`apfs_has_changes(path, since)`**：标量函数，基于 Spotlight 索引检测指定目录内是否有文件变更，耗时 50-200ms（详见 §4.5.4）
- **`apfs_scan` 增量参数 `since`**：只返回指定时间之后有变更的文件，实现毫秒级增量更新（详见 §4.5.4）
- **设计目标**：让纯 SQL/CLI 用户无需后台进程即可感知文件变更，完全符合 DuckDB 无状态查询模型

### Phase 2 已设计（镜像解析相关）
- **APFS 镜像解析** (`apfs_image`)：解析 `.dmg`/`.raw` 等 APFS 镜像文件，无需挂载直接查询（详见 5.3 节）

### Phase 3+ 远期方向
- **加密卷支持**：支持通过密码或恢复密钥解锁 APFS 加密卷（FileVault）
- **APFS 快照读取**：通过 snapshot transaction ID 读取镜像中的历史快照
- **文件内容搜索**：利用 Spotlight `kMDItemTextContent` 属性实现全文检索
- **文件哈希计算**：增加 `md5`/`sha256` 列，用于查找重复文件
- **文件内容提取**：从镜像中提取特定文件的实际内容（`apfs_read_file`）
- **FSEvents 监听**：~~实现文件变更实时推送到 DuckDB 表~~ → 已设计替代方案：`apfs_has_changes()` + `since` 参数（见 §4.5），无需后台线程
- **跨平台支持**：Linux 上使用 `nftw` + `inotify`，Windows 上使用 NTFS MFT（活跃扫描）；APFS 镜像解析本身已是跨平台的
- **持久化索引**：将扫描结果保存为 DuckDB 数据库文件，避免每次重启重建

## 15. 项目结构与仓库规划

### 15.1 当前结构分析

当前 apfs 扩展代码放在 DuckDB 主仓库的两个位置：

```
duckdb/                          ← DuckDB 主仓库（fork 自 duckdb/duckdb）
├── extension/apfs/              ← C++ 扩展代码（in-tree 方式）
│   ├── CMakeLists.txt
│   ├── apfs_extension.cpp
│   ├── apfs_fts_scanner.cpp
│   ├── apfs_spotlight_scanner.cpp
│   └── include/
└── apfs/                        ← Web UI + 文档（不参与扩展编译）
    ├── docs/
    └── ui/go-server/
```

**问题**：
1. `extension/apfs/` 作为 in-tree 扩展放在 DuckDB 主仓库中，但 apfs 不是 DuckDB 官方扩展
2. 如果要给其他人使用，需要附带整个 DuckDB 仓库
3. `apfs/` 目录是独立的 Web UI 项目，与 DuckDB 编译无关，放在主仓库根目录不规范

### 15.2 DuckDB 扩展的两种开发模式

| 模式 | 代码位置 | 适用场景 | 提交方式 |
|------|---------|---------|---------|
| **In-tree（仓库内）** | `extension/<name>/` | DuckDB 官方核心扩展（parquet、json、icu 等） | 直接提交到 DuckDB 主仓库 |
| **Out-of-tree（仓库外）** | 独立 Git 仓库 | 第三方扩展、社区扩展、实验性扩展 | 独立仓库，通过 git submodule 引用 DuckDB |

**apfs 属于第三方扩展，应该使用 Out-of-tree 模式。**

### 15.3 推荐方案：Out-of-tree 扩展独立仓库

基于 [duckdb/extension-template](https://github.com/duckdb/extension-template) 模板，将 apfs 迁移为独立仓库：

```
apfs-extension/                  ← 独立 Git 仓库
├── .github/workflows/           ← CI/CD（编译、测试、发布）
├── duckdb/                      ← DuckDB 源码（git submodule）
├── extension-ci-tools/          ← DuckDB CI 工具链（git submodule）
├── src/                         ← C++ 扩展源码
│   ├── apfs_extension.cpp
│   ├── apfs_fts_scanner.cpp
│   ├── apfs_spotlight_scanner.cpp
│   └── include/
│       ├── apfs_extension.hpp
│       ├── apfs_fts_scanner.hpp
│       └── apfs_spotlight_scanner.hpp
├── test/sql/                    ← sqllogictest 测试文件
│   └── apfs/
│       ├── test_apfs_load.test
│       ├── test_apfs_scan_fts.test
│       └── ...
├── ui/                          ← Web UI（Go 后端 + 前端）
│   └── go-server/
├── docs/                        ← 文档
│   ├── design.md
│   ├── build-guide.md
│   └── README.md
├── CMakeLists.txt               ← 扩展构建配置
├── Makefile                     ← 快捷编译命令
├── extension_config.cmake       ← DuckDB 扩展注册
├── vcpkg.json                   ← 依赖管理（如需要）
└── README.md                    ← 项目说明
```

### 15.4 迁移步骤（后续执行）

1. **基于模板创建仓库**：
   ```bash
   # 使用 DuckDB 官方模板
   gh repo create apfs-extension --template duckdb/extension-template
   ```

2. **迁移源码**：
   ```bash
   # C++ 扩展代码
   cp -r extension/apfs/include/* apfs-extension/src/include/
   cp extension/apfs/*.cpp apfs-extension/src/
   
   # 测试文件
   cp -r test/sql/apfs/* apfs-extension/test/sql/apfs/
   
   # Web UI
   cp -r apfs/ui/* apfs-extension/ui/
   
   # 文档
   cp -r apfs/docs/* apfs-extension/docs/
   ```

3. **配置 git submodule**：
   ```bash
   cd apfs-extension
   git submodule add https://github.com/duckdb/duckdb.git duckdb
   git submodule update --init --recursive
   ```

4. **编译独立扩展**：
   ```bash
   cd apfs-extension
   make                    # 自动使用 submodule 中的 DuckDB 编译
   ```

5. **从 DuckDB 主仓库清理**：
   ```bash
   cd duckdb
   rm -rf extension/apfs/
   rm -rf apfs/
   rm -rf test/sql/apfs/
   # 从 extension_config_local.cmake 中移除 duckdb_extension_load(apfs)
   ```

### 15.5 当前开发阶段的临时方案

在迁移到独立仓库之前，**当前的 in-tree 方式是可以正常工作的**，只是不便于分发。临时方案：

- 继续在 DuckDB 主仓库的 fork 中开发
- 通过 `extension_config_local.cmake` 注册（该文件已被 `.gitignore` 忽略）
- 分发时只需复制编译产物（`duckdb` CLI 或 `.duckdb_extension` 文件）

## 16. 扩展分发方案

### 16.1 如何将 apfs 扩展给其他 DuckDB 使用

有三种方式将 apfs 扩展提供给其他人使用：

#### 方式一：分发编译好的 DuckDB CLI（推荐，最简单）

```bash
# 编译 Release 版
cd /path/to/duckdb
make

# 分发这个文件即可（约 42MB，已包含 apfs 扩展）
cp build/release/duckdb /target/path/

# 接收方直接使用
./duckdb -c "SELECT * FROM apfs_search('test') LIMIT 5;"
```

**优点**：零配置，开箱即用
**缺点**：需要分发完整的 DuckDB 二进制，42MB

#### 方式二：分发 .duckdb_extension 动态库

```bash
# 编译产物位置
ls build/release/extension/apfs/apfs.duckdb_extension

# 接收方加载
./duckdb -c "LOAD '/path/to/apfs.duckdb_extension'; SELECT * FROM apfs_search('test') LIMIT 5;"
```

**优点**：体积小，可给已有 DuckDB 安装添加功能
**缺点**：
- 扩展必须与 DuckDB 版本**严格匹配**（版本+平台+编译器）
- 未签名的扩展需要 `SET allow_unsigned_extensions=true` 才能加载
- macOS 需要同架构（arm64/x86_64）

#### 方式三：搭建私有扩展仓库

```sql
-- 接收方配置自定义扩展仓库
SET custom_extension_repository = 'http://your-server.com/extensions';
INSTALL apfs;
LOAD apfs;
```

扩展仓库的 URL 格式：
```
http://your-server.com/extensions/{duckdb_version}/{platform}/apfs.duckdb_extension.gz
```

其中 `platform` 为 `osx_arm64` 或 `osx_amd64`。

**优点**：用户体验最好，一行命令安装
**缺点**：需要搭建和维护 HTTP 服务器

### 16.2 扩展版本兼容性

**关键约束**：`.duckdb_extension` 文件与 DuckDB 版本**强绑定**。编译扩展时使用的 DuckDB 版本必须与加载扩展时的 DuckDB 版本完全一致。

```
编译时：DuckDB v1.4.4 + apfs → apfs.duckdb_extension (v1.4.4)
加载时：DuckDB v1.4.4 → ✅ 可以加载
加载时：DuckDB v1.5.0 → ❌ 版本不匹配，拒绝加载
```

这是因为 DuckDB 内部 C++ ABI 在不同版本间可能不兼容。动态扩展通过入口函数的版本号校验来防止不兼容加载。

### 16.3 签名与安全

DuckDB 默认只加载**已签名**的扩展。第三方扩展未经 DuckDB 官方签名，加载时需要：

```sql
-- 方式一：启动时参数
./duckdb -unsigned

-- 方式二：SQL 设置
SET allow_unsigned_extensions = true;
LOAD '/path/to/apfs.duckdb_extension';
```

## 17. DuckDB 扩展工作原理

### 17.1 扩展加载机制

```
用户执行 LOAD apfs
    │
    ▼
ExtensionHelper::LoadExtension()
    │
    ├── 检查扩展是否已静态链接 ──── 是 → 直接调用 Load()
    │
    └── 否 → 动态加载
         │
         ├── 查找 .duckdb_extension 文件
         │   ├── ~/.duckdb/extensions/{version}/{platform}/apfs.duckdb_extension
         │   └── 或用户指定路径
         │
         ├── 版本校验（C API 版本号）
         │
         ├── 签名校验（除非 allow_unsigned_extensions=true）
         │
         ├── dlopen() 加载共享库
         │
         ├── dlsym("apfs_duckdb_cpp_init") 查找入口函数
         │
         └── 调用入口函数 → LoadInternal(loader)
              │
              ├── loader.RegisterFunction(apfs_scan)
              ├── loader.RegisterFunction(apfs_search)
              └── 扩展功能注册完毕
```

### 17.2 TableFunction 执行流程

当用户执行 `SELECT * FROM apfs_scan('/Users/max', 'fts')` 时：

```
SQL 解析 → Binder 识别 apfs_scan 为 TableFunction
    │
    ▼
1. Bind 阶段（仅调用一次）
   ApfsScanBind(context, input, return_types, names)
   │── 解析参数：path="/Users/max", mode="fts"
   │── 定义返回列 schema：path/name/extension/size/... (11列)
   └── 返回 BindData（包含 path 和 mode）
    │
    ▼
2. Init 阶段（仅调用一次）
   ApfsScanInit(context, input)
   │── mode="fts" → fts_open("/Users/max", FTS_PHYSICAL | FTS_NOCHDIR)
   └── 返回 GlobalState（包含 fts_handle）
    │
    ▼
3. Scan 阶段（循环调用直到返回 0 行）
   ApfsScanFunction(context, data, output)
   │── 循环 fts_read() 最多 STANDARD_VECTOR_SIZE(2048) 次
   │── 填充 DataChunk：
   │   output.data[0] = path    (VARCHAR)
   │   output.data[1] = name    (VARCHAR)
   │   output.data[2] = extension (VARCHAR)
   │   output.data[3] = size    (BIGINT)
   │   ...
   │── output.SetCardinality(count)
   └── count=0 时表示扫描结束
    │
    ▼
DuckDB 执行引擎处理 WHERE/ORDER BY/GROUP BY 等
    │
    ▼
返回 QueryResult 给用户
```

### 17.3 静态链接 vs 动态加载对比

| 维度 | 静态链接 | 动态加载 |
|------|---------|---------|
| **编译方式** | `build_static_extension` → `.a` 静态库链入 CLI | `build_loadable_extension` → `.duckdb_extension` 共享库 |
| **使用方式** | 启动后直接可用，无需 `LOAD` | 需要 `LOAD 'path'` 或 `INSTALL` + `LOAD` |
| **产物位置** | `build/release/duckdb`（二进制内） | `build/release/extension/apfs/apfs.duckdb_extension` |
| **版本耦合** | 与 DuckDB 同版本编译 | 必须与目标 DuckDB 版本严格匹配 |
| **适用场景** | 开发调试、自用部署 | 分发给已有 DuckDB 安装的用户 |
| **安全限制** | 无（已编译进二进制） | 需签名或 `allow_unsigned_extensions=true` |

### 17.4 C 入口点机制

每个 DuckDB C++ 扩展必须导出一个 C 函数作为动态加载的入口点：

```cpp
extern "C" {
DUCKDB_CPP_EXTENSION_ENTRY(apfs, loader) {
    duckdb::LoadInternal(loader);
}
}
```

宏 `DUCKDB_CPP_EXTENSION_ENTRY(apfs, loader)` 展开为：

```cpp
void apfs_duckdb_cpp_init(duckdb::ExtensionLoader &loader)
```

动态加载时，DuckDB 通过 `dlsym(handle, "apfs_duckdb_cpp_init")` 查找此符号并调用。静态链接时，通过编译时注册表直接调用。
