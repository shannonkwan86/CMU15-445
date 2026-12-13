//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// transaction.h
//
// Identification: src/include/concurrency/transaction.h
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#pragma once

#include <fmt/format.h>
#include <atomic>
#include <bitset>
#include <cstddef>
#include <deque>
#include <limits>
#include <list>
#include <memory>
#include <mutex>  // NOLINT
#include <string>
#include <thread>  // NOLINT
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "common/config.h"
#include "common/logger.h"
#include "execution/expressions/abstract_expression.h"
#include "storage/page/page.h"
#include "storage/table/tuple.h"

namespace bustub {

class TransactionManager;

/**
 * 事务状态。
 */
enum class TransactionState { RUNNING = 0, TAINTED, COMMITTED = 100, ABORTED };

/**
 * 事务隔离级别。自 2023 Fall 起，P3/P4 不再使用 READ_UNCOMMITTED。
 */
enum class IsolationLevel { READ_UNCOMMITTED, SNAPSHOT_ISOLATION, SERIALIZABLE };

class TableHeap;
class Catalog;
using table_oid_t = uint32_t;
using index_oid_t = uint32_t;

/** 表示指向该 Tuple 前一个版本的链接 */
struct UndoLink {
  /* 前一个版本所在的事务 ID */
  txn_id_t prev_txn_{INVALID_TXN_ID};
  /* 前一个版本在 `prev_txn_` 中的 undo log 索引 */
  int prev_log_idx_{0};

  friend auto operator==(const UndoLink &a, const UndoLink &b) {
    return a.prev_txn_ == b.prev_txn_ && a.prev_log_idx_ == b.prev_log_idx_;
  }

  friend auto operator!=(const UndoLink &a, const UndoLink &b) { return !(a == b); }

  /* 检查该 undo link 是否指向有效对象。 */
  auto IsValid() const -> bool { return prev_txn_ != INVALID_TXN_ID; }
};

struct UndoLog {
  /* 该日志是否为删除标记 */
  bool is_deleted_;
  /* 标记该 undo log 修改了哪些列 */
  std::vector<bool> modified_fields_;
  /* 仅包含被修改列的局部 Tuple */
  Tuple tuple_;
  /* 该 undo log 对应版本的时间戳 */
  timestamp_t ts_{INVALID_TS};
  /* 指向更早版本 undo log 的链接 */
  UndoLink prev_version_{};
};

/**
 * Transaction 用于追踪单个事务相关的所有信息。
 */
class Transaction {
 public:
  explicit Transaction(txn_id_t txn_id, IsolationLevel isolation_level = IsolationLevel::SNAPSHOT_ISOLATION)
      : isolation_level_(isolation_level), thread_id_(std::this_thread::get_id()), txn_id_(txn_id) {}

  ~Transaction() = default;

  DISALLOW_COPY(Transaction);

  /** @return 运行该事务的线程 ID */
  inline auto GetThreadId() const -> std::thread::id { return thread_id_; }

  /** @return 该事务的 ID */
  inline auto GetTransactionId() const -> txn_id_t { return txn_id_; }

  /** @return 去掉最高位后的事务 ID。仅可用于调试，绝不要使用或存储该值。 */
  inline auto GetTransactionIdHumanReadable() const -> txn_id_t { return txn_id_ ^ TXN_START_ID; }

  /** @return 该事务的临时时间戳（temporary timestamp） */
  inline auto GetTransactionTempTs() const -> timestamp_t { return txn_id_; }

  /** @return 该事务的隔离级别 */
  inline auto GetIsolationLevel() const -> IsolationLevel { return isolation_level_; }

  /** @return 该事务的状态 */
  inline auto GetTransactionState() const -> TransactionState { return state_; }

  /** @return 读时间戳（read_ts） */
  inline auto GetReadTs() const -> timestamp_t { return read_ts_; }

  /** @return 提交时间戳（commit_ts） */
  inline auto GetCommitTs() const -> timestamp_t { return commit_ts_; }

  /** 修改一条已存在的 undo log。 */
  inline auto ModifyUndoLog(int log_idx, UndoLog new_log) {
    std::scoped_lock<std::mutex> lck(latch_);
    undo_logs_[log_idx] = std::move(new_log);
  }

  /** @return 新追加的 undo log 在当前事务中的 UndoLink */
  inline auto AppendUndoLog(UndoLog log) -> UndoLink {
    std::scoped_lock<std::mutex> lck(latch_);
    undo_logs_.emplace_back(std::move(log));
    return {txn_id_, static_cast<int>(undo_logs_.size() - 1)};
  }

  inline auto AppendWriteSet(table_oid_t t, RID rid) {
    std::scoped_lock<std::mutex> lck(latch_);
    write_set_[t].insert(rid);
  }

  inline auto GetWriteSets() -> const std::unordered_map<table_oid_t, std::unordered_set<RID>> & { return write_set_; }

  inline auto AppendScanPredicate(table_oid_t t, const AbstractExpressionRef &predicate) {
    std::scoped_lock<std::mutex> lck(latch_);
    scan_predicates_[t].emplace_back(predicate);
  }

  inline auto GetScanPredicates() -> const std::unordered_map<table_oid_t, std::vector<AbstractExpressionRef>> & {
    return scan_predicates_;
  }

  inline auto GetUndoLog(size_t log_id) -> UndoLog {
    std::scoped_lock<std::mutex> lck(latch_);
    return undo_logs_[log_id];
  }

  inline auto GetUndoLogNum() -> size_t {
    std::scoped_lock<std::mutex> lck(latch_);
    return undo_logs_.size();
  }

  /** 用于 leaderboard 基准测试中的在线垃圾回收（online GC）。对于 stop-the-world GC，直接从 txn_map 中移除事务即可。 */
  inline auto ClearUndoLog() -> void {
    std::scoped_lock<std::mutex> lck(latch_);
    undo_logs_.clear();
  }

  void SetTainted();

 private:
  friend class TransactionManager;

  // 以下字段只能由 TransactionManager 修改（且必须持有 txn manager 锁）。

  /** 该事务的状态。 */
  std::atomic<TransactionState> state_{TransactionState::RUNNING};

  /** 读时间戳（read_ts） */
  std::atomic<timestamp_t> read_ts_{0};

  /** 提交时间戳（commit_ts） */
  std::atomic<timestamp_t> commit_ts_{INVALID_TS};

  /** 保护事务级 undo logs 及下方所有字段的互斥锁。 */
  std::mutex latch_;

  /**
   * @brief 存储 undo logs。其他 undo log / table heap 会以 (txn_id, index) 形式引用这里的条目，
   * 因此只能向该 vector 追加或原地更新，不能删除其中的元素。
   */
  std::vector<UndoLog> undo_logs_;

  /** 存储本事务写入过的 Tuple 的 RID 集合 */
  std::unordered_map<table_oid_t, std::unordered_set<RID>> write_set_;
  /** 存储本事务执行过的所有扫描谓词（scan predicates） */
  std::unordered_map<table_oid_t, std::vector<AbstractExpressionRef>> scan_predicates_;

  // 以下字段在事务创建时设定，之后永不改变。

  /** 事务的隔离级别。 */
  const IsolationLevel isolation_level_;

  /** 启动该事务的线程 ID。 */
  const std::thread::id thread_id_;

  /** 该事务的 ID。 */
  const txn_id_t txn_id_;
};

}  // namespace bustub

template <>
struct fmt::formatter<bustub::IsolationLevel> : formatter<std::string_view> {
  // parse is inherited from formatter<string_view>.
  template <typename FormatContext>
  auto format(bustub::IsolationLevel x, FormatContext &ctx) const {
    using bustub::IsolationLevel;
    string_view name = "unknown";
    switch (x) {
      case IsolationLevel::READ_UNCOMMITTED:
        name = "READ_UNCOMMITTED";
        break;
      case IsolationLevel::SNAPSHOT_ISOLATION:
        name = "SNAPSHOT_ISOLATION";
        break;
      case IsolationLevel::SERIALIZABLE:
        name = "SERIALIZABLE";
        break;
    }
    return formatter<string_view>::format(name, ctx);
  }
};

template <>
struct fmt::formatter<bustub::TransactionState> : formatter<std::string_view> {
  // parse is inherited from formatter<string_view>.
  template <typename FormatContext>
  auto format(bustub::TransactionState x, FormatContext &ctx) const {
    using bustub::TransactionState;
    string_view name = "unknown";
    switch (x) {
      case TransactionState::RUNNING:
        name = "RUNNING";
        break;
      case TransactionState::ABORTED:
        name = "ABORTED";
        break;
      case TransactionState::COMMITTED:
        name = "COMMITTED";
        break;
      case TransactionState::TAINTED:
        name = "TAINTED";
        break;
    }
    return formatter<string_view>::format(name, ctx);
  }
};
