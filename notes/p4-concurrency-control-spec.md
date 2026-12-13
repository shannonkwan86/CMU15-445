# Project #4 - 并发控制（Concurrency Control）中文文档

> 原文链接：https://15445.courses.cs.cmu.edu/fall2025/project4/  
> 原文更新日期：Dec 07, 2025  
> 适用学期：CMU 15-445/645 Fall 2025

---

## 概述（Overview）

在本项目中，你将通过实现**乐观多版本并发控制（Optimistic Multi-Version Concurrency Control, MVOCC）**为 BusTub 增加事务支持。项目包含四个必做任务和两个排行榜基准测试：

- **Task #1**：时间戳（Timestamps）
- **Task #2.1**：存储格式（Storage Format）
- **Task #2.2**：顺序扫描 / Tuple 检索（Sequential Scan / Tuple Retrieval）
- **Task #3**：MVCC 执行器（MVCC Executors）
- **Task #4**：主键索引（Primary Key Index）

本项目必须独立完成（不允许组队）。开始前，请先从公共 [BusTub 仓库](https://github.com/cmu-db/bustub) 拉取最新代码（`git pull public master`），然后重新运行 `cmake` 配置 Makefile。

建议在写代码前先把整篇文档通读**一遍**。如果时间紧（文档较长），至少先仔细阅读 Task 1 和 Task 2 的内容，因为其中包含大量具体的实现指导——这比漏掉关键信息、写错后再推倒重来要快得多。

- **发布日期**：Nov 10, 2025
- **截止日期**：Dec 07, 2025 @ 11:59pm

---

## 背景知识（Background）

在之前的项目中，BusTub 是一个单版本的 DBMS。现在你需要在**不修改底层表存储架构（即 TableHeap）**的前提下为其增加 MVCC 支持。这套 MVCC 协议的高层设计与 [HyPer](https://hyper-db.de/) 和 [DuckDB](https://duckdb.org) 等数据库类似。

该协议的存储模型与课上讲过的 delta table 架构类似：对于每一条存储的 Tuple，DBMS 会额外在 **undo logs** 中记录 Tuple 的增量变化（deltas）。TableHeap 中的基础 Tuple 与其对应的 undo logs / deltas 共同构成一条单向链表，称为**版本链（version chain）**。借助版本链，DBMS 在逻辑上“保存”了该 Tuple 的所有历史版本——但实际只存储版本之间的增量（deltas），而不是完整副本。

DBMS 将 undo logs 保存在每个事务的内存工作区中，而事务对象本身保存在 `TransactionManager` 的内存数据结构中。生产级数据库会将这些日志持久化到磁盘，但本项目不要求在 BusTub 中持久化。

你需要先为所有事务实现 **`SNAPSHOT ISOLATION`**（快照隔离）级别，然后在 Task #4.4 中扩展并发控制协议以支持 **`SERIALIZABLE`**（可串行化）隔离级别。

在每个测试用例中，所有事务都运行在相同的隔离级别下。所有并发测试用例都是公开的，所有隐藏测试用例都是单线程的。在 Gradescope 上可以看到每个测试用例的说明。

---

## 项目规范（Project Specification）

与之前项目一样，框架已经提供了你需要实现的类与 API。**除非明确说明，不要修改预定义函数的签名或删除预定义成员变量**，否则测试代码将无法通过，你会失去相应分数。你可以按需添加私有的辅助函数和成员变量。

本项目中你大概率需要修改的文件列表：

- `src/include/concurrency/transaction_manager.h`
- `src/concurrency/transaction_manager.cpp`
- `src/include/execution/execution_common.h`
- `src/execution/execution_common.cpp`
- `src/include/execution/executors/seq_scan_executor.h`
- `src/execution/seq_scan_executor.cpp`
- `src/include/execution/executors/index_scan_executor.h`
- `src/execution/index_scan_executor.cpp`
- `src/include/execution/executors/insert_executor.h`
- `src/execution/insert_executor.cpp`
- `src/include/execution/executors/update_executor.h`
- `src/execution/update_executor.cpp`
- `src/include/execution/executors/delete_executor.h`
- `src/execution/delete_executor.cpp`
- `src/include/concurrency/watermark.h`
- `src/concurrency/watermark.cpp`

本项目中会很有帮助的类与函数：

- `TableHeap`（`src/include/storage/table/table_heap.h`）：`MakeIterator`、`GetTuple`、`GetTupleMeta`、`UpdateTupleMeta`、`UpdateTupleInPlace`、`MakeEagerIterator`（以及从 Task #3.6 起所有带 `Lock` 的函数）。
- `Tuple`（`src/include/storage/table/tuple.h`）：`SetRid`、`GetRid`、其他 `Tuple` 构造函数、`Empty`、`IsTupleContentEqual`、`GetValue`。
- `Value`（`src/include/type/value.h`）：`ValueFactory::Get____`、`ValueFactory::GetNullValueByType`、`CompareExactlyEquals`。
- `Schema`（`src/include/catalog/schema.h`）：`GetColumn`、`GetColumnCount`。
- `TransactionManager`（`src/include/concurrency/transaction_manager.h`）：`UpdateUndoLink`、`GetUndoLink`、`GetUndoLog`、`GetUndoLogOptional`、`UpdateTupleAndUndoLink`、`GetTupleAndUndoLink`。
- `Transaction`（`src/include/concurrency/transaction.h`）：所有成员函数，以及 `UndoLink` 和 `UndoLog` 结构体。

你可能会频繁对 `std::optional` 做映射，可以用类似语法简化代码：
`auto x = opt.has_value() ? operation(*opt) : std::nullopt;`

也可以使用结构化绑定：`auto [meta, tuple] = iter->GetTuple();`。

本项目的正确性依赖于 Project #1 和 Project #2 的正确性。即使 Project #3 没有全部完成，你也能在本项目拿满分，因为你会基于 MVCC 存储重写大部分访问方法执行器。不过：
- **Task 4.2** 需要 Project #3 中“将顺序扫描优化为索引扫描”的优化器规则正常工作；
- **排行榜测试（Leaderboard）** 需要 Project #3 中的聚合执行器（Aggregation Executor）正常工作。

官方不提供之前项目的参考解答。

---

## Task #1 - 时间戳（Timestamps）

在 BusTub 中，每个事务会被分配两个时间戳：**读时间戳（read timestamp）**和**提交时间戳（commit timestamp）**。在本任务中，你需要在 `TransactionManager` 中正确实现时间戳的分配。

### 1.1 时间戳分配（Timestamp Allocation）

当一个事务开始（`Begin`）时，它会被分配一个 `read_ts`，等于**最近一次已提交事务的 `commit_ts`**。从高层看，它记录了数据库最新一次原子写入的时间点，决定了该事务能安全、正确读取的数据范围——即当前事务可见的最新 Tuple 版本。

当一个事务提交（`Commit`）时，它会被分配一个**单调递增的 `commit_ts`**。`commit_ts` 决定了事务的串行化顺序；由于每个已提交事务的 `commit_ts` 唯一，也可以用它来唯一标识已提交事务。

下图展示了对 TableHeap 中 4 条 Tuple（A、B、C、D）进行多次写入/更新后的 TableHeap 与版本链：

![1-1-ts](https://15445.courses.cs.cmu.edu/fall2025/project4/img/1-1-ts.png)

图中 A1 表示 Tuple A 的第 1 个版本，A3 表示第 3 个版本，A4 表示第 4 个版本（也是最新/当前“真实”版本）。B4、C4 实际上分别是 B、C 的第 3 个版本，这里只是为了方便与提交时间戳对应而这样编号。

时间戳（`ts=#`）表示各版本所属事务的提交时间戳。例如 `[A1, B1, C1]` 属于 `commit_ts = 1` 的事务（简称事务 1），`[A3, B3, D3]` 属于事务 3，最近提交的是事务 4（`[A4, B4, C4]`）。

- 假设某个事务的 `read_ts = 3`，意味着它在事务 3 提交**之后**、事务 4 提交**之前**开始，因此只能看到 `[A3, B3, C2, D3]`：
  - 对 A、B、C：无法看到 `ts = 4` 的版本（相对 `read_ts = 3` 属于“未来”），必须沿 undo log 链向后找，取遇到的第一个 `ts <= 3` 的版本（分别为 A3、B3、C2）。
  - 对 D：TableHeap 中的当前版本本身 `ts = 3`，可直接读取。
- 再如，如果 `read_ts = 2`，该事务只能看到 `[A2, B1, C2]`，因为 D 是在时间戳 3 才创建的。

你需要在 `TransactionManager::Begin` 和 `TransactionManager::Commit`（参见 `src/include/concurrency/transaction_manager.h`）中为事务分配正确的 `read_ts` 和 `commit_ts`。框架已提供 `TransactionManager::Abort` 的初始代码，Task #1 拿满分不需要改 `Abort`。

### 1.2 水位线（Watermark）

**Watermark（水位线）**是所有尚未提交或中止的运行中事务里的**最小 `read_ts`**；如果当前没有任何运行中的事务，则 watermark 等于最新的 `commit_ts`。最简单的做法是遍历 `txn_map_` 找最小 `read_ts`，但效率太低。

本任务要求实现一个 **`O(log N)`** 时间复杂度的算法来维护 watermark（参见 `watermark.h` 和 `watermark.cpp`），并在事务开始/提交/中止时调用 `Watermark::AddTxn` 和 `Watermark::RemoveTxn`。

实现方式不止一种：参考实现用哈希表做到了均摊 `O(1)`，C++ 标准库里也有合适的容器（如 `std::map` / `std::multiset` 等）可以轻松实现 `O(log N)`。

完成后应通过 `TxnTimestampTest`（`test/txn/txn_timestamp_test.cpp`）中的所有测试用例。

---

## Task #2 - 存储格式与顺序扫描（Storage Format and Sequential Scan）

BusTub 将事务数据保存在三个地方：
1. **TableHeap**：始终保存最新的 Tuple 数据；
2. **TransactionManager**：为每条 Tuple 保存指向其最新一条 UndoLog 的指针（`PageVersionInfo`）；
3. **每个 Transaction 的工作区**：保存该事务创建的 UndoLog，记录它如何修改了 Tuple。

下图展示了包含 `PageVersionInfo` 以及各事务工作区中 UndoLog 的整体结构（虚线不是裸指针，而是通过 `TransactionManager` 建立的逻辑连接）：

![2-1-storage-format](https://15445.courses.cs.cmu.edu/fall2025/project4/img/2-1-storage-format.png)

要按给定的 `read_ts` 检索某条 Tuple，你需要：
1. 收集所有发生在该时间戳之后的修改（即 UndoLog）；
2. 从 TableHeap 中的最新版本出发，依次回滚（“撤销”）这些 UndoLog，还原出历史版本。

这与课上讲的 delta table 模型类似，只是没有物理上的 delta table，而是将增量记录存放在各事务的内存工作区中（不落盘），以简化实现。

### 数据结构与辅助函数

建议结合初始代码阅读本节，后续任务遇到困惑时也可以回来查阅：

- **`TableHeap`**（`src/include/storage/table/table_heap.h`）：存储 `Tuple` 和 `TupleMeta`。单线程测试可用 `GetTuple`、`GetTupleMeta`、`UpdateTupleInPlace`、`InsertTuple`；并发任务会用到带锁版本（如 `UpdateTupleInPlaceWithLockAcquired`）。
- **`Transaction`**（`src/include/concurrency/transaction.h`）：追踪事务运行时状态与数据。
- **`UndoLog`**：记录事务对某条 Tuple 的修改/删除信息。每个事务用 `std::vector<UndoLog>` 保存它修改过的每条 Tuple 的增量。应通过 `ModifyUndoLog` 修改已有 UndoLog，通过 `AppendUndoLog` 追加新 UndoLog。把单个事务的所有 UndoLog 集中存放，便于提交/中止时统一处理。
- **`UndoLink`**：指向某条 `UndoLog` 的逻辑指针，用于把同一条 Tuple 的所有 `UndoLog` 串成版本链：

```cpp
/** 表示指向该 Tuple 前一个版本的链接 */
struct UndoLink {
  /* 前一个版本所在的事务 ID */
  txn_id_t prev_txn_{INVALID_TXN_ID};
  /* 前一个版本在 `prev_txn_` 中的 undo log 索引 */
  int prev_log_idx_{0};
};
```

`UndoLink{prev_txn_: txn5, prev_log_idx_: i}` 指向 `txn5` 的 `undo_logs_` 中的第 `i` 条。可通过 `GetUndoLog` / `GetUndoLogOptional`（定义在 `src/concurrency/transaction_manager_impl.cpp`）读取目标 `UndoLog`。当 `prev_txn_ == INVALID_TXN_ID` 时表示该链接无效，因此仅在确定有效时调用 `GetUndoLog`，否则应使用 `GetUndoLogOptional`。

### 2.1 Tuple 重建（Tuple Reconstruction）

本任务要求在 `execution_common.cpp` 中实现 `ReconstructTuple`。在项目推进过程中，很多逻辑会在多个模块间复用，你可以把公共辅助函数都放在 `execution_common.cpp` 中。

`ReconstructTuple` 接收 4 个参数：
- Tuple 的 `Schema`；
- `base_tuple`（TableHeap 中的最新 Tuple）；
- `base_meta`（TableHeap 中的 `TupleMeta`）；
- `undo_logs`（按修改时间**从新到旧**排列的 UndoLog 列表）。

重建示例：

![2-2-undo-log](https://15445.courses.cs.cmu.edu/fall2025/project4/img/2-2-undo-log.png)

- **Base Tuple**（TableHeap 中最新版本）总是包含 Schema 中所有列的值（完整且有效的 Tuple）。
- **UndoLog** 只包含该次操作**被修改的列**，并带有一个 `is_deleted_` 标记，表示整条 Tuple 在该历史版本处于删除状态。

Base Tuple 的 `meta` 和 UndoLog 都有 `is_deleted_` 标记，且它们不一定相同。在 Task 4.2 中，你需要在已有 RID 上重新“插入”一条曾被删除的 Tuple（想象反复插入与删除同一主键），此时就需要借助 UndoLog 中的 `is_deleted_`。下图展示了带删除标记的版本链（**务必注意：UndoLog 是沿时间向回倒推的**，可以试着反推出导致该版本链的操作序列）：

![2-2-undo-log-with-del](https://15445.courses.cs.cmu.edu/fall2025/project4/img/2-2-undo-log-with-del.png)

**重要**：`ReconstructTuple` 应直接应用传入的所有 `undo_logs`，**不要**检查 `base_meta` 或 `undo_logs` 中的时间戳，也不要访问参数列表之外的任何数据。换言之，调用方必须确保不要把多余的 UndoLog 传给 `ReconstructTuple`。

`UndoLog` 的内部结构如下：

![2-4-undo-log-format](https://15445.courses.cs.cmu.edu/fall2025/project4/img/2-4-undo-log-format.png)

- `modified_fields_`：长度为表 Schema 列数的 `std::vector<bool>`。第 `k` 位为 `true` 表示该 UndoLog 记录了第 `k` 列的旧值。
- `tuple_`：局部 `Tuple`，其列数等于 `modified_fields_` 中 `true` 的个数。要从中取出各列值，需要根据表 Schema 和 `modified_fields_` 构造出局部 `Schema`，再用局部 `Schema` 提取列值。
- `ts_`：该 UndoLog 对应历史版本的 `commit_ts`。
- `prev_version_`：指向更早一条 UndoLog 的 `UndoLink`；若已到链尾，其 `prev_txn_` 为 `INVALID_TXN_ID`，可用 `prev_version_.IsValid()` 快速判断。再次提醒：`ReconstructTuple` **不需要**检查 `ts_` 和 `prev_version_`，它们由调用方用来决定收集哪些 UndoLog。

建议先在纸上针对上图（4 列 Tuple，修改第 2、3 列）写出伪代码，再推广到任意列数、任意修改列组合和任意长度的 `undo_logs`，然后再编码实现 `ReconstructTuple`。

### 2.2 顺序扫描 / Tuple 检索（Sequential Scan / Tuple Retrieval）

本任务需要重写 Project #3 的 `SeqScanExecutor`，使其能根据事务的 `read_ts` 读取历史版本的数据。

对从 TableHeap 扫到的每条 Tuple，都要收集直到 `read_ts` 为止的 UndoLog，重建历史版本并输出。你需要在 `execution_common.cpp` 中实现 `CollectUndoLogs`，返回按当前事务 `read_ts` 重建该 Tuple 所需的 UndoLog 列表。

根据当前事务的 `read_ts`，需要处理三种情况：
1. **TableHeap 中的 Tuple 对当前 `read_ts` 已经可见**（通过检查 `base_meta.ts_` 判断）：无需撤销，直接返回空 vector。
2. **TableHeap 中的 Tuple 被其他未提交事务修改过，或其时间戳比当前 `read_ts` 更新**：沿版本链遍历，收集所有发生在 `read_ts` 之后的 UndoLog（直到遇到第一个 `ts <= read_ts` 的版本并包含它）。
3. **TableHeap 中的 Tuple 包含当前事务自己的修改**（读取自己改过的 Tuple）：详见下文说明。

为了在不改动时间戳类型（`int64_t`）的前提下支持情况 3，BusTub 使用高位比特作为标记来表示**临时时间戳（temporary timestamp）**：
- 合法的 `commit_ts` 范围为 `[0, TXN_START_ID - 1]`。
- `TXN_START_ID` 定义为 64 位整数的**次高位**（`1 << 62`）。
- 如果时间戳次高位为 1（`>= TXN_START_ID`），说明该 Tuple 正在被某个未提交事务修改，该时间戳即该事务的**临时时间戳**：`TXN_START_ID + txn_human_readable_id`。
- **`UndoLog` 中绝不应包含临时时间戳**（后续章节会解释原因）。
- *之所以不用最高位（`1 << 63`），是因为 `int64_t` 是有符号数，置最高位会变成负数，破坏直接用 `<` / `>` 比较大小的性质。*

BusTub 中第一个事务 ID 就是 `TXN_START_ID` 且单调递增。**务必分清：事务 ID 与提交时间戳不是一回事，尽管两者都单调递增。** 日志和调试时可通过 `GetTransactionIdHumanReadable()` 去掉高位得到易读 ID；获取当前事务的临时时间戳请直接调用 `GetTransactionTempTs()`（定义在 `transaction.h`），不要手算。

用 `txn***` 表示易读 ID 为 `***` 的事务。例如当前事务是 `txn3`，扫到 `base_meta.ts_ == TXN_START_ID + 3`，就说明最新版本是自己改的，处理方式与情况 1 相同（直接可读，返回空 vector）。请思考：如果看到的是**另一个**未提交事务的临时时间戳，该怎么处理？

#### 示例

假设 `txn9` 更新了 Tuple A：
- `txn9` 用 `GetTransactionTempTs()` 将 Tuple A 的 `ts_` 设为 `TXN_START_ID + 9`；
- 当 `txn9` 提交时，将 Tuple A 的 `ts_` 替换为自己的 `commit_ts`；
- 其他事务只需将 `ts_` 与 `TXN_START_ID` 比较，即可判断该版本是已提交还是未提交。

为便于图示，下图中把 `TXN_START_ID` 简化为 `1000`（因此 `1009` 表示 `txn9` 的临时时间戳）：

![2-3-seqscan](https://15445.courses.cs.cmu.edu/fall2025/project4/img/2-3-seqscan.png)

- 假设 `txn9`（未提交，`read_ts = 3`）做全表扫描，结果应为：`[(A, 9), (B, 9), (C, 2), (D, 9)]`。
  - A、B、D 都是 `txn9` 自己改的（`ts = 1009`），直接读最新版本，无需遍历 UndoLog。
  - C 的 `ts = 4 > 3`，沿版本链找到第一个 `ts <= 3` 的版本 `(C, 2)`。
- 假设另一个事务 `read_ts = 4` 做全表扫描，结果应为：`[(A, 3), (B, 3), (C, 4)]`。
  - A、B 当前被 `txn9` 修改（`ts = 1009`），沿版本链找到 `ts <= 4` 的 `(A, 3)` 和 `(B, 3)`。
  - C 的 `ts = 4 <= 4`，直接读 `(C, 4)`。
  - D 是 `txn9` 新插的未提交 Tuple，没有更早的版本链，因此对该事务而言**不存在**，跳过不返回。一般地，如果在给定 `read_ts` 下找不到任何可见的历史版本，就当作该 Tuple 不存在（`CollectUndoLogs` 返回 `std::nullopt`）。

注意：测试用例比上述示例更复杂，需要正确处理 `NULL` 值和非整型数据类型。

实现完 `CollectUndoLogs` 和 `ReconstructTuple` 后，MVCC 版 `SeqScanExecutor` 就很清晰了：通过 `GetTupleAndUndoLink` 原子获取 `base_meta`、`base_tuple` 和首条 `undo_link`，再调用上述两个函数即可。

测试会手动构造事务和 TableHeap 内容，无需先实现 InsertExecutor。完成后应通过 `TxnScanTest` 的全部测试。

---

## Task #3 - MVCC 执行器（MVCC Executors）

本任务要求实现数据修改执行器：Insert、Delete 和 Update。从本任务起，你的实现将不再兼容 Project #3（本项目只使用定长数据类型 Schema）。

### 3.1 Insert 执行器（Insert Executor）

实现方式与 Project #3 类似：在 TableHeap 中创建新 Tuple，并正确设置 `TupleMeta`（时间戳设为当前事务的临时时间戳 `GetTransactionTempTs()`），同时通过 `AppendWriteSet` 将新 RID 加入写集合。下图展示了 `txn9` 插入 `(D, 3)` 的过程：

![3-1-insert](https://15445.courses.cs.cmu.edu/fall2025/project4/img/3-1-insert.png)

框架提供了 `UpdateTupleInPlace` 和 `UpdateUndoLink` 两个辅助函数，它们类似原子 CAS（compare-and-swap），支持传入 `check` 回调：

```cpp
UpdateUndoLink(rid, new_undo_link, check_function) {
  获取 table heap 锁 / undo link 锁
  读取当前 table heap / undo link 数据
  调用用户提供的 check 函数，若失败则返回 false
  更新数据并返回 true
}
```

本任务的所有测试都是单线程的，因此可以先给 `check` 传 `nullptr` 并分别调用 `UpdateTupleInPlace` 和 `UpdateUndoLink`。但在后续并发测试中，必须原子地读取/更新 `Tuple` 和 `UndoLink`，避免如下竞态：
1. `txn1` 调用 `GetTuple` 检查能否更新；
2. `txn2` 修改了该 Tuple 和它的 `UndoLink`；
3. `txn1` 再调用 `GetUndoLink`，拿到了不一致的 `UndoLink`；
4. `txn1` 基于错误信息覆盖了 Tuple 和 `UndoLink`。

因此并发场景应使用 `UpdateTupleAndUndoLink` 和 `GetTupleAndUndoLink`（`src/concurrency/transaction_manager_impl.cpp`）。从 Task 4.2 起，需要利用 `check` 回调在多线程并发更新时检测写写冲突。

### 3.2 提交（Commit）

同一时刻只允许一个事务执行 `Commit`，通过 `TransactionManager::commit_mutex_` 保证。你需要扩展 Task 1 中写的 `Commit` 逻辑，参考流程如下：

1. 加 `commit_mutex_` 锁；
2. 获取本次提交的 `commit_ts`（这里应使用 `last_commit_ts_.load() + 1`，而不是在这里就 `fetch_add(1)`——请结合 `Begin` 思考为什么！）；
3. 遍历该事务写集合（`write_set_`）中所有修改过的 Tuple，将它们在 TableHeap 中的 `TupleMeta.ts_` 更新为该 `commit_ts`（所有修改类执行器 Insert/Update/Delete 都必须正确维护写集合）；
4. 将事务状态置为 `COMMITTED`；
5. 更新事务的 `commit_ts_`；
6. 更新 `last_commit_ts_`（此时再 `fetch_add(1)` 或 `store`）。

![3-2-commit](https://15445.courses.cs.cmu.edu/fall2025/project4/img/3-2-commit.png)

#### `TxnMgrDbg`

**强烈建议在此刻就实现调试函数 `TxnMgrDbg`**，用于打印 TableHeap 内容以及每条 Tuple 的版本链。**如果你没写这个函数就去求助，助教会先让你把它写完。**

测试用例会在每个关键操作后调用 `TxnMgrDbg`，你可以在其中打印任意调试信息。可以参考 [BusTub Web Shell](https://15445.courses.cs.cmu.edu/fall2025/bustub/) 中的 `\dbgmvcc {table_name}` 命令（在 Chrome 按 F12 可看控制台）。你的输出无需像 Web Shell 那么华丽，类似下面这样即可（取自 `txn_scan_test` 的 `CollectUndoLogTest`）：

```text
RID=0/0 ts=1 tuple=(1, 1.000000, <NULL>)
RID=0/1 ts=2 tuple=(2, 2.000000, <NULL>)
  txn1@0 (1, 1.000000, _) ts=1
RID=0/2 ts=3 tuple=(3, 3.000000, <NULL>)
  txn3@0 (2, 2.000000, _) ts=2
  txn1@1 (1, 1.000000, _) ts=1
RID=0/3 ts=3 tuple=(3, 3.000000, <NULL>)
RID=0/4 ts=4 tuple=(4, 4.000000, <NULL>)
  txn4@0 (3, 3.000000, _) ts=3
RID=0/5 ts=4 <del marker> tuple=(2, 2.000000, <NULL>)
  txn4@1 (2, 2.000000, _) ts=2
RID=0/6 ts=4 tuple=(4, 4.000000, <NULL>)
  txn4@2 <del> ts=2
  txn1@2 (1, 1.000000, <NULL>) ts=1
RID=0/7 ts=txn2 tuple=(100, 100.000000, <NULL>)
RID=0/8 ts=txn2 tuple=(100, 100.000000, <NULL>)
  txn2@0 (1, 1.000000, _) ts=1
RID=0/9 ts=txn5 tuple=(400, 400.000000, <NULL>)
  txn5@0 (4, 4.000000, _) ts=4
  txn1@3 (1, 1.000000, _) ts=1
```

#### 交互式测试

可以使用 `bustub-shell` 与官方 Web Shell 对比：

```bash
make -j`nproc` shell && ./bin/bustub-shell
bustub> CREATE TABLE t1(v1 int, v2 int);
bustub> INSERT INTO t1 VALUES (1, 1), (2, 2), (3, 3);
bustub> \dbgmvcc t1 -- 调用你的 TxnMgrDbg 打印版本链
bustub> BEGIN;
txn?> INSERT INTO t1 VALUES (4, 4);
txn?> \txn -1
bustub> SELECT * FROM t1; -- 新插入的行对其他事务应不可见
bustub> \txn ? -- 切回刚才看到的事务 ID
txn?> COMMIT;
```

也可以用 `bustub-nc-shell`（需安装 `nc`）开多终端进行并发事务交互测试：

```bash
make -j`nproc` nc-shell && ./bin/bustub-nc-shell
bustub> CREATE TABLE t1(v1 int, v2 int);
bustub> INSERT INTO t1 VALUES (1, 1), (2, 2), (3, 3);
bustub> \dbgmvcc t1
# 另一个终端
nc 127.0.0.1 23333
bustub> INSERT INTO t1 VALUES (4, 4);
# 再一个终端
nc 127.0.0.1 23333
bustub> SELECT * FROM t1; -- 对此事务不可见
bustub> COMMIT;
```

从本任务起，所有测试用例都用 SQL 编写。只要 SQL 查询结果与参考输出一致即可得分。测试不检查版本链的精确格式，但会检查 **`UndoLog` 的数量**和 **TableHeap 中 Tuple 的数量**，确保你正确且高效地维护版本链；同时也会用你的 `ReconstructTuple` 验证生成的 `UndoLog` 是否正确。

### 3.3 生成 UndoLog（Generate Undo Log）

在实现 Update 和 Delete 执行器之前，先实现 `GenerateNewUndoLog` 和 `GenerateUpdatedUndoLog`。给定原 `base_tuple` 和修改后的 `target_tuple`，返回应保存在当前事务中的 `UndoLog`。

务必理解两者的区别：假设同一事务对同一条 Tuple 做了多次更新，我们要求**同一事务对每个 RID 最多只保留一条 `UndoLog`**。
- `GenerateNewUndoLog`：用于当前事务**第一次**修改该 Tuple；
- `GenerateUpdatedUndoLog`：用于当前事务**再次**修改该 Tuple 时，将新变化合并进已有的那条 `UndoLog`。

需要考虑三种情况：
- **Update**：根据 `base_tuple` 和 `target_tuple` 生成 `UndoLog`。如果不是本事务对该 Tuple 的首次修改，则用 `GenerateUpdatedUndoLog` 合并到原有 `UndoLog` 中。**一个事务对每个 RID 最多只能有一条 UndoLog；再次更新时只更新 TableHeap 中的 base tuple 以及当前事务已有的那条 UndoLog。**
- **Delete**：需要将整条 Tuple 存入 `UndoLog`，以便后续完整重建。思考一下在同一事务内先改后删等组合场景该如何处理。
- **Insert**：Task 3.1 的插入总是在 TableHeap 中新建 RID，不需要 `UndoLog`。但在 Task 4.2 中，可能会把新 Tuple 插回一个已被删除的旧 RID，此时 `base_tuple == nullptr` 即代表这种情况。

计算 `UndoLog` 时，`Tuple::IsTupleContentEqual` 和 `Value::CompareExactlyEquals` 会很有用。

### 3.4 Update 与 Delete 执行器（Update & Delete Executor）

Update 和 Delete 的逻辑非常相似，核心是：**先检测写写冲突（write-write conflict）**，再生成/更新 `UndoLog` 并修改 TableHeap。

#### 写写冲突检测

- 若一条 Tuple 正在被**另一个未提交事务**修改，其他事务不允许修改它；若尝试修改，发生写写冲突，当前事务应中止。
- 另一种常见写写冲突：事务 B 开始后，事务 A 删除/修改了某条 Tuple 并**提交**（其 `commit_ts > B.read_ts`），随后事务 B 再尝试修改/删除同一条 Tuple，也属于写写冲突。
- 检测到写写冲突时：将当前事务状态设为 `TAINTED`（`txn->SetTainted()`），并抛出 `ExecutionException` 标记该 SQL 语句失败（`ExecuteSqlTxn` 会返回 `false`）。本任务暂不要求实现真正的 `Abort` 回滚逻辑，测试也不会调用 `Abort`。

**Pipeline Breaker**：`UpdateExecutor` 必须实现为 pipeline breaker——先将子执行器的所有输出 Tuple 缓冲到本地容器，再逐条计算新 Tuple 并写回 TableHeap（防止边扫边改引发 Halloween Problem 等问题）。

本任务测试均为单线程，因此检测写写冲突只需检查 `base_meta.ts_`。下图展示了修改前需要处理的各种情况：

![3-4-write-conflict](https://15445.courses.cs.cmu.edu/fall2025/project4/img/3-4-write-conflict.png)

1. `txn10` 删除了 `(A, 2)` 且未提交；`read_ts = 3` 的 `txn9` 仍可读到旧版本 `(A, 2)`，但若尝试写则会冲突。
2. 对 B：如果除 `txn9` 外的任何其他事务（如 `txn10`）尝试更新/删除，必须因写写冲突而中止。
3. 对 C：另一事务在 `commit_ts = 4` 将 `(C, 2)` 改为了 `(C, 4)`；`read_ts = 3` 的 `txn9` 虽可读 `(C, 2)`，但若尝试更新/删除，因存在比 `read_ts` 更新的已提交版本（`4 > 3`），必须因写写冲突而中止。
4. **自修改（Self-modification）**：若该 Tuple 已被**当前事务自己**修改过（`base_meta.ts_ == txn->GetTransactionTempTs()`），**不是**写写冲突！

#### 修改流程

通过写写冲突检查后（建议封装成辅助函数）：
1. 用 `GenerateNewUndoLog` 或 `GenerateUpdatedUndoLog` 创建/更新 UndoLog；
2. 更新该 Tuple 的 `UndoLink` 指向新 UndoLog；
3. 更新 TableHeap 中的 base tuple 和 `TupleMeta`（步骤 2 和 3 可通过 `UpdateTupleAndUndoLink` 原子完成）。

Delete 示例：

![3-4-delete](https://15445.courses.cs.cmu.edu/fall2025/project4/img/3-4-delete.png)

Update 示例：

![3-4-update](https://15445.courses.cs.cmu.edu/fall2025/project4/img/3-4-update.png)

**请务必在写代码前彻底看懂上面两张图！**

#### 同一事务内的连续多次修改

下图中，`txn9` 依次把 Tuple 改为 `(A, 4)` → `(A, 5)` → `(B, 5)` → `(A, 5)` → 删除。整个过程中 `txn9` 只保留**一条** `UndoLog`。当从 `(B, 5)` 改回 `(A, 5)` 时，虽然从头算起只有第 2 列变了，但官方**推荐只向已有 `UndoLog` 增量添加/保留被修改列（不移除已记录的列）**，这样更容易处理并发问题：

![3-4-update-2](https://15445.courses.cs.cmu.edu/fall2025/project4/img/3-4-update-2.png)

下一种情况：`txn9` 先插入一条新 Tuple，又改了几次，最后自己把它删了。这种情况下可以直接在 TableHeap 上原地修改，**无需生成任何 `UndoLog`**：

![3-4-update-3](https://15445.courses.cs.cmu.edu/fall2025/project4/img/3-4-update-3.png)

图中最后将其提交时间戳设为 `0`，因为这条 Tuple 由 `txn9` 插入又被 `txn9` 删除，从未真正对外存在过。但如果版本链上**有** UndoLog，则必须设为实际的 `commit_ts`（而不能是 0），以便低 `read_ts` 事务能顺着版本链读到历史版本。在 Task #4.4 之前，你也可以忽略这个特殊优化、按常规 commit 逻辑处理，只要每个时间戳下都能读出正确数据即可。

由于本项目只使用定长类型，`UpdateTupleInPlace` 不会抛出异常。

总结 Update / Delete 步骤：
1. 从子执行器获取 RID（注意 Update 先全部缓冲）；
2. 计算更新后的 Tuple；
3. 若为自修改：更新 TableHeap 中的 Tuple，并在当前事务已有对应 UndoLog 时更新该 UndoLog；
4. 否则：生成新 UndoLog 并链接到版本链头部，同时更新 TableHeap。

完成后应通过 `TxnExecutorTest` 中除垃圾回收（GC）之外的所有测试。

### 3.5 Stop-the-world 垃圾回收（Garbage Collection）

初始代码中，事务加入 `txn_map_` 后从未被移除，因为低 `read_ts` 的事务可能需要读取其中的 UndoLog。但如果系统运行了成千上万个事务，许多旧事务的 UndoLog 早已被更新的版本覆盖，不再需要保存。

本任务实现手动触发的 `TransactionManager::GarbageCollection()`。测试只在**所有事务暂停**时调用它，因此不用担心 GC 期间的并发竞态。

在 Task 1 中你已经实现了 watermark（系统中所有运行中事务的最小 `read_ts`）。现在你需要：
- 遍历所有表的 TableHeap 及其版本链，找出**仍可能被 `read_ts == watermark` 的事务访问到的 UndoLog**（注意：对 watermark 事务都不可见的 UndoLog，对系统中*所有*运行中事务都不可见）。
- 若某个事务处于 `COMMITTED` 或 `ABORTED` 状态，且其包含的 UndoLog 中**没有任何一条**对 watermark 事务可见，则可以直接将该事务从 `txn_map_` 中移除。

下图示例中，`watermark = 3`，`txn1`、`txn2`、`txn9` 均已提交：
- `txn1` 的所有 UndoLog（`ts = 1`）都已被 `ts <= 3` 的更新覆盖，不再可达，因此直接移除 `txn1`；
- `txn2` 的 `(A, 2)` 不可达，但 `(C, 2)` 仍可达（没有 `ts <= 3` 的更新覆盖它），因此暂时不能移除 `txn2`。

![3-5-garbage-collection](https://15445.courses.cs.cmu.edu/fall2025/project4/img/3-5-garbage-collection.png)

移除 `txn1` 后，版本链中会留下指向已移除事务的悬空 `UndoLink`（图中虚线）。**你不需要去清理或置空这些悬空指针。** 如果你的实现正确，`SeqScanExecutor` 永远不会解引用它们（因为它们都在 watermark 之下）。不过仍建议在代码中加断言确保不会访问到它们。

完成后应通过全部 `TxnExecutorTest`。

### 3.6 中止（Abort）

在此之前，进入 `TAINTED` 状态的事务留下的修改会一直阻塞其他事务对同一 Tuple 的写入。本任务要求实现 `TransactionManager::Abort`，回滚该事务的所有修改，使其他事务可以继续写入这些 Tuple。

有两种可选设计方案：

#### 方案 #1

![5-abort-2](https://15445.courses.cs.cmu.edu/fall2025/project4/img/5-abort-2.png)

回滚 `txn9` 时，将 TableHeap 恢复为修改前的值与时间戳（`ts = 3`），但保留 `txn9` 的 UndoLog 在链上。实现更简单，但版本链中会出现两条时间戳同为 3 的记录，顺序扫描/索引扫描必须能正确处理这种情况；而且被中止事务的 UndoLog 无法立即回收，必须等 watermark 推进。

#### 方案 #2

![5-abort](https://15445.courses.cs.cmu.edu/fall2025/project4/img/5-abort.png)

回滚 `txn9` 时，通过 `UpdateTupleAndUndoLink` / `GetTupleAndUndoLink` 原子地恢复 TableHeap **并**将 `UndoLink` 摘回指向 `prev_version_`。采用此方案，被中止的事务无需等待 watermark 即可安全移除。

其他注意事项：
- 若事务插入了一条全新的 Tuple（没有 UndoLog），Abort 时只需将其设为删除标记（`is_deleted = true`）且 `ts = 0`（BusTub 的 `commit_ts` 从 1 开始，因此 0 是安全的）。
- **不需要**回滚索引修改：已插入索引的项留在索引中即可。
- **不需要**物理删除 TableHeap 中的 Tuple：回滚插入只需置为删除标记。
- 必须允许**多线程并发 Abort**：不要在 `Abort` 全程持有 `commit_mutex_` 或其他全局锁。

---

## Task #4 - 主键索引（Primary Key Index）

BusTub 支持通过如下方式创建主键索引：

```sql
CREATE TABLE t1(v1 int PRIMARY KEY);
CREATE TABLE t1(v1 int, v2 int, PRIMARY KEY(v1, v2));
```

当 `CREATE TABLE` 指定主键时，BusTub 会自动创建一个 `is_primary_key == true` 的索引。每张表最多只有一个主键索引，用于保证主键唯一性。测试不会使用 `CREATE INDEX` 创建二级索引，因此无需维护二级索引。

### 4.1 索引插入（Index Insert）

需要修改 `InsertExecutor` 以维护主键索引，并处理**多线程并发插入相同主键**的情况。插入步骤：

1. 先查索引中是否已存在该主键。若存在，则中止事务*。
   - *仅适用于 Task 4.1。做到 Task 4.2 时，索引可能指向一条已删除的 Tuple，此时**不应**直接中止。*
   - *（关于 `TAINTED`：将事务置为 `TAINTED` 并抛 `ExecutionException`，`ExecuteSql` 会返回 `false`。若尚未实现 Abort，TableHeap 中残留的 Tuple 仍应触发后续事务的写写冲突。）*
2. 在 TableHeap 中创建新 Tuple，时间戳设为当前事务的临时时间戳；
3. 将新 Tuple 的 `(key, rid)` 插入主键索引。若违反唯一约束，索引的 `InsertEntry` 应返回 `false`。

在步骤 (1) 和 (3) 之间，其他线程可能已经抢先插入了相同主键。此时步骤 (3) 会返回 `false`，当前事务必须中止（设为 `TAINTED` 并抛异常）；TableHeap 中会留下一个没有索引项指向它的孤立 Tuple。

下图展示 `txn9` 分别尝试插入 A、B、C 的过程（省略了 `PageVersionInfo`）：

![4-1-insert-index](https://15445.courses.cs.cmu.edu/fall2025/project4/img/4-1-insert-index.png)

- **插入 A**：索引中已存在 A，违反唯一约束，中止。
- **插入 B**：索引中无冲突，先写 TableHeap，再插索引。
- **插入 C**：并发 `txn10` 抢在 `txn9` 步骤 (2) 和 (3) 之间完成了插入，导致 `txn9` 插索引失败，`txn9` 进入 `TAINTED` 状态。

> 此时暂不需要实现 MVCC 版 `IndexScanExecutor`。测试会使用范围查询而非等值查询，避免触发 SeqScan 转 IndexScan 的优化规则。

完成后应通过本项目的第一个并发测试（多线程并发插入相同主键）。

### 4.2 索引扫描、删除与更新（Index Scan, Delete, & Update）

本任务为 Delete、Update 执行器添加主键索引支持，并实现 MVCC 版的 `IndexScanExecutor`。

**核心不变式**：一旦某个主键条目在索引中被创建，它将**永远指向同一个 RID，即使该 Tuple 被标记删除也绝不从索引中移除**。这样更早的事务仍能通过 `IndexScanExecutor` 顺着该 RID 的版本链访问历史数据。

因此必须回头改造 `InsertExecutor`：当要插入的主键在索引中已存在，且其指向的 Tuple 已被删除时，**不要**创建新 RID，而是像 Update 一样**复用该 RID，原地更新这条被删除的 Tuple**（并正确处理写写冲突与唯一性检查）。

下图示例：`(B, 2)` 被 `commit_ts = 3` 的事务删除，但索引中 `B -> RID` 保持不变。当 `txn9` 插入 `(B, 3)` 时，复用原 RID，把删除标记更新为新 Tuple 并挂上 UndoLog：

![4-2-update-index](https://15445.courses.cs.cmu.edu/fall2025/project4/img/4-2-update-index.png)

从本任务起，必须考虑多线程并发更新同一 RID 的竞态（例如多个事务同时更新同一 `UndoLink`）：必须正确中止冲突事务，确保**恰好只有一个**事务成功且不丢数据。请务必使用 `UpdateTupleAndUndoLink` / `GetTupleAndUndoLink` 并传入 `check` 回调来保证原子性。

注意上图中存在短暂的瞬间：TableHeap 中的（已删除）Tuple 与首条 UndoLog 具有相同时间戳，你的 `SeqScanExecutor` / `IndexScanExecutor` 也必须能正确处理这一情况。

### 4.3 主键更新（Primary Key Updates）

当 `UPDATE` 语句修改了主键列时，必须实现为：**先对旧主键执行删除（Delete），再对新主键执行插入（Insert）**。

下图展示了 `txn9` 执行 `UPDATE table SET col1 = col1 + 1`（`col1` 为主键）的完整过程：

1. 初始状态（含新插入的 `(2, B)`）：

![4-3-update-pk](https://15445.courses.cs.cmu.edu/fall2025/project4/img/4-3-update-pk.png)

2. 第一阶段：先把所有待更新的旧 Tuple 全部标记删除：

![4-3-update-pk-2](https://15445.courses.cs.cmu.edu/fall2025/project4/img/4-3-update-pk-2.png)

3. 第二阶段：把更新后的 Tuple 按新主键逐一插回表中（复用已有 RID 或分配新 RID）：

![4-3-update-pk-3](https://15445.courses.cs.cmu.edu/fall2025/project4/img/4-3-update-pk-3.png)

4. 最后提交事务：

![4-3-update-pk-4](https://15445.courses.cs.cmu.edu/fall2025/project4/img/4-3-update-pk-4.png)

### 4.4 可串行化校验（Serializable Verification）

如果事务运行在 `SERIALIZABLE` 隔离级别，提交时必须验证是否满足可串行化。BusTub 采用 **OCC 后向校验（backward validation）**，且需要考虑动态数据库中的新插入和删除记录。

实现步骤：
- 每次调用 `SeqScanExecutor` 或 `IndexScanExecutor` 时，将扫描谓词（scan predicate）记录到当前事务中（`AppendScanPredicate`）；并正确维护所有事务的 `write_set_`。
- 提交时执行校验：
  1. **只读事务**无需校验，直接通过；
  2. 收集所有在当前事务 `read_ts` **之后提交**的事务（称为“冲突事务”）；
  3. 收集这些冲突事务修改过的所有 RID；
  4. 对每条被修改的 Tuple，遍历其版本链，收集直到当前事务 `read_ts` 为止的所有 UndoLog，逐条重放检查是否与当前事务的扫描谓词相交（检测幻读 / phantom）：
     - **Insert**：检查新 Tuple 是否满足当前事务的任意扫描谓词，满足则中止；
     - **Delete**：检查被删 Tuple 是否满足当前事务的任意扫描谓词，满足则中止；
       - *边界情况*：某事务先插入再删除同一 Tuple，在 TableHeap 中只留下一条删除标记——这应视为无操作（no-op），而非 Delete；
     - **Update**：同时检查更新前的 **before image** 和更新后的 **after image**，任一满足当前事务的任意扫描谓词则中止；
       - 若某事务修改了 Tuple 后又改回原值（留下将某些列更新为相同值的 UndoLog），仍应按普通更新处理，必要时中止；
       - 若事务 1 把 X 改成 Y，事务 2 又把 Y 改回 X，而 `txn3` 在事务 1 之前开始、在事务 2 之后提交，也必须能检测到 X 曾被修改过的冲突。

如果事务在提交阶段校验失败需要中止，应**直接执行 Abort 逻辑回滚修改，并将状态设为 `ABORTED`**（而不是 `TAINTED`）。

这种基础校验方式效率较低（同一时刻只能有一个事务进入校验，且遍历所有潜在冲突写集逐条求值）。排行榜测试中可以考虑实现并行校验或**精确锁（precision locking，按属性级而非记录级检查）**。

在 Shell 中测试 `SERIALIZABLE`：

```bash
./bin/bustub-shell
bustub> set global_isolation_level=serializable;
```

Netcat Shell：

```bash
./bin/bustub-nc-shell --serializable
```

---

## 排行榜基准测试（Leaderboard Benchmark - T-NET）

> 可选加分项，详情简述如下：

1. **Benchmark #1 - Snapshot Isolation 下的代币转账**：

```sql
CREATE TABLE terriers(terrier int primary key, token int);
-- 每个事务：从 Y 转 A 个 token 给 X
UPDATE terriers SET token = token + A WHERE terrier = X;
UPDATE terriers SET token = token - A WHERE terrier = Y;
```

2. **Benchmark #2 - Serializable 下的交易网络**：
   - 同网络转账免手续费，跨网络收 3% 手续费；同时并发执行“邀请加入网络（+1000 奖励）”和“自建新网络（-1000 注册费）”事务，全部运行在 `SERIALIZABLE` 级别。

3. **优化提示**：
   - 排行榜测试**不会**调用 Task 3 的 stop-the-world GC，需要在扫描/提交/中止时做更细粒度的在线 GC（注意：某些测试在提交后仍需读取 `commit_ts`，因此在线 GC 应调用 `txn->ClearUndoLog()` 清空日志缓冲，而不是把事务从 `txn_map_` 中删掉）。
   - 可实现并行 Serializable 校验或 precision locking。
   - 排行榜按**吞吐量（速度）**和**空间占用（系统内 Tuple + UndoLog 总行数的峰值）**分别排名给加分（不得用全局锁串行化事务、不得故意降低吞吐来压低空间、不得探测是否运行在排行榜测试下）。

---

## 开发与检查说明（Instructions）

### 代码格式与静态检查

必须遵守 Google C++ Style Guide，以下任一检查失败将导致**本项目 0 分**：

```bash
make format
make check-lint
make check-clang-tidy-p4
```

### 内存泄漏检查

Debug 模式默认开启 ASAN / LSAN（macOS 仅支持 ASAN）。如果 ASAN 影响调试器使用，可临时关闭：

```bash
cmake -DCMAKE_BUILD_TYPE=Debug -DBUSTUB_SANITIZER= ..
```

### 开发提示

- `BUSTUB_ASSERT` 仅在 Debug 模式生效；无论 Debug/Release 都要执行的断言请用 `BUSTUB_ENSURE`。
- 编译异常时 `make clean` 不会彻底重置构建，需删除 `build/` 后重新 `cmake ..`。

---

## 评分标准（Grading Rubric）

评分维度：测试正确性、无内存泄漏、代码格式与 lint 合规。

### 分数分布

- **截止到 Task 4.1**：正确实现 MVCC 协议可获得 **75 分**（此分数线内只有 1 个并发测试）。
- **Task 4.2、4.3、4.4**：拿满 **100 分**；工作量通常与前面拿 75 分的部分相当。

---

## 提交（Submission）

在 `build/` 目录下执行：

```bash
make format
make check-clang-tidy-p4
make submit-p4
```

会在仓库根目录生成 `project4-submission.zip`（本仓库提交前别忘了再跑 `python3 gradescope_sign.py` 把 `GRADESCOPE.md` 签入 zip）。
