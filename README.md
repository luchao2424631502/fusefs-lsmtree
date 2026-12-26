# funnyfuse

funnyfuse 是一个正在开发的用户态文件系统项目，目标是利用 RocksDB 的键值存储语义构建文件系统，探索文件系统操作与 RocksDB 数据操作之间的映射。

项目计划通过 FUSE 接收文件操作请求，使用 RocksDB 持久化文件系统的数据与元数据。目前面向 macOS，使用 C 语言和 RocksDB C API 开发，通过 macFUSE 提供 FUSE 3 接口。工程由 CMake 管理构建和 Workflow，RocksDB 依赖由 vcpkg 管理。

## RocksDB 存储方案

第一版计划支持目录（DIR）和普通文件（REG）。inode 元数据、目录项和文件内容分别存储，使用 inode 编号构造对应的 RocksDB key。

| Key 格式 | Value | 用途 |
| --- | --- | --- |
| `inode:<ino>` | 通过 protobuf-c 序列化的 inode 元数据 | 查询节点属性（`getattr`） |
| `entry:<parent_ino>:<name>` | 子节点的 inode 编号 | 查找目录项（`lookup`）、枚举目录（`readdir`） |
| `data:<ino>` | 普通文件的原始内容字节 | 读取和写入文件内容（`read`、`write`） |
| `next_ino` | 下一个可分配的 inode 编号 | 分配新节点的编号 |

例如，根目录的 inode 编号为 1，根目录下有一个 inode 编号为 2 的普通文件 `a.txt`，则存储记录如下：

```text
inode:1         -> 根目录元数据
entry:1:a.txt   -> 2
inode:2         -> a.txt 的元数据
data:2          -> a.txt 的内容
next_ino        -> 3
```

inode 元数据记录节点类型、权限、所有者、所属组和链接数等属性。目录额外保存父目录的 inode 编号，普通文件额外保存文件大小。

首次初始化（Init）时，已实现创建根 inode（`FUSE_ROOT_ID = 1`）并写入 `inode:1`，其父目录编号为 1，初始链接数为 2。后续引入 inode 分配器时，计划利用 RocksDB WriteBatch 同时保存根 inode 和 `next_ino = 2`。

目录项按父目录编号组织。`lookup` 通过父目录编号和名字定位单个目录项，`readdir` 按目录项 key 的共同前缀进行遍历。`.` 和 `..` 由目录枚举逻辑根据当前目录和父目录的 inode 编号生成。第一版将普通文件内容保存为单个 value，以简化数据读写。

## 实现进度与下一步目标

- [x] 完成 Remount 校验：通过 `fs_backend_get_inode(FUSE_ROOT_ID, &root)` 读取根 inode，确认记录存在、类型为目录、父目录编号为 1。校验失败时终止挂载并清理资源。
- [x] 实现并注册 `.getattr` 回调：根据 inode 编号读取持久化元数据，将 `fs_inode` 转换为 `struct stat`，通过 `fuse_reply_attr()` 返回属性；区分 `ENOENT` 和 `EIO`。
- [x] 实际验证 Init、卸载、Remount 后的 `stat`，确认根目录属性可以正确恢复。
- [ ] 打通读目录流程：在存储层实现 `entry:<parent_ino>:<name>` 的查询与前缀遍历（RocksDB Iterator），在 FUSE 层实现并注册 `.lookup` 与 `.readdir` 回调（生成 `.` 和 `..`），验证对挂载点执行 `ls -la`。
- [ ] 支持创建节点：引入 `next_ino` 分配器，使用 RocksDB WriteBatch 在 `Init` 时原子写入 `inode:1` 与 `next_ino = 2`，并实现创建目录（`.mkdir`）与目录项原子持久化，打通 `mkdir` → `lookup` → `readdir` 闭环。

## 构建

需要 CMake 3.25 或以上、Xcode Command Line Tools 和 `pkg-config`。从 [macFUSE 官网](https://macfuse.github.io/) 安装包含 FUSE 3 的版本后，运行 `pkg-config --modversion fuse3` 检查安装。

在项目根目录初始化 vcpkg。提交号与 `vcpkg.json` 的基线一致。

```sh
git init .vcpkg
git -C .vcpkg fetch --depth 1 https://github.com/microsoft/vcpkg.git a883d1219da1209e38c5bec577673ae309788a89
git -C .vcpkg checkout --detach FETCH_HEAD
./.vcpkg/bootstrap-vcpkg.sh -disableMetrics
```

运行 Workflow，完成配置、编译和测试。配置时 vcpkg 会安装 RocksDB 和 protobuf-c，编译时由 CMake 根据 `proto/inode.proto` 自动生成 C 代码。

```sh
cmake --workflow --preset macos
```

CTest 会调用 FUSE 3 的 `fuse_version()`，并使用 RocksDB 的 C API 在临时数据库中写入并读回一个键值。测试无需挂载文件系统。
