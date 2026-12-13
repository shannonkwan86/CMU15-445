//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// transaction_manager.cpp
//
// Identification: src/concurrency/transaction_manager.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "concurrency/transaction_manager.h"

#include <memory>
#include <mutex>  // NOLINT
#include <optional>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>

#include "catalog/catalog.h"
#include "catalog/column.h"
#include "catalog/schema.h"
#include "common/config.h"
#include "common/exception.h"
#include "common/macros.h"
#include "concurrency/transaction.h"
#include "execution/execution_common.h"
#include "storage/table/table_heap.h"
#include "storage/table/tuple.h"
#include "type/type_id.h"
#include "type/value.h"
#include "type/value_factory.h"

namespace bustub {

/**
 * 开启一个新事务。
 * @param isolation_level 可选的事务隔离级别。
 * @return 初始化完成的新事务指针
 */
auto TransactionManager::Begin(IsolationLevel isolation_level) -> Transaction * {
  std::unique_lock<std::shared_mutex> l(txn_map_mutex_);
  auto txn_id = next_txn_id_++;
  auto txn = std::make_unique<Transaction>(txn_id, isolation_level);
  auto *txn_ref = txn.get();
  txn_map_.insert(std::make_pair(txn_id, std::move(txn)));

  // TODO(P4): 在此处设置时间戳（read_ts）。下方会更新 Watermark。
  txn_ref->read_ts_ = last_commit_ts_.load();
  running_txns_.AddTxn(txn_ref->read_ts_);
  return txn_ref;
}

/** @brief 校验事务是否满足可串行化（serializability）。测试不会直接调用此函数，你可以按需修改或删除。 */
auto TransactionManager::VerifyTxn(Transaction *txn) -> bool {
  // 1. 只读事务在快照隔离下天然可串行化，无需校验；未扫描过任何表也无冲突
  if (txn->GetWriteSets().empty() || txn->GetScanPredicates().empty()) {
    return true;
  }

  const auto read_ts = txn->GetReadTs();
  const auto &scan_predicates = txn->GetScanPredicates();

  // 2. 在共享锁下收集所有在当前事务 read_ts 之后提交的冲突事务写集，随后立刻释放锁避免重入死锁
  std::unordered_map<table_oid_t, std::unordered_set<RID>> conflict_rids;
  {
    std::shared_lock<std::shared_mutex> lck(txn_map_mutex_);
    for (const auto &[other_id, other_txn] : txn_map_) {
      if (other_id == txn->GetTransactionId()) {
        continue;
      }
      if (other_txn->GetTransactionState() != TransactionState::COMMITTED || other_txn->GetCommitTs() <= read_ts) {
        continue;
      }
      for (const auto &[table_oid, rids] : other_txn->GetWriteSets()) {
        if (scan_predicates.count(table_oid) == 0) {
          continue;
        }
        conflict_rids[table_oid].insert(rids.begin(), rids.end());
      }
    }
  }

  auto matches_predicates = [](const Tuple &tuple, const Schema &schema,
                               const std::vector<AbstractExpressionRef> &preds) -> bool {
    for (const auto &pred : preds) {
      if (pred == nullptr) {
        return true;
      }
      auto val = pred->Evaluate(&tuple, schema);
      if (!val.IsNull() && val.GetAs<bool>()) {
        return true;
      }
    }
    return false;
  };

  // 3. 对每个被冲突事务改过的 RID，沿版本链重放直到 read_ts，检查改后与改前版本是否命中扫描谓词
  for (const auto &[table_oid, rids] : conflict_rids) {
    auto table_info = catalog_->GetTable(table_oid);
    auto *table_heap = table_info->table_.get();
    const auto &schema = table_info->schema_;
    const auto &preds = scan_predicates.at(table_oid);

    for (const auto &rid : rids) {
      auto [meta, base_tuple, undo_link] = GetTupleAndUndoLink(this, table_heap, rid);

      // 3a. 检查最新已提交版本（after image）；若为删除态或未提交临时版本则跳过
      if (!meta.is_deleted_ && meta.ts_ > read_ts && meta.ts_ < TXN_START_ID) {
        if (matches_predicates(base_tuple, schema, preds)) {
          return false;
        }
      }

      // 3b. 沿 UndoLog 链逐步回溯至 read_ts（含），检查每一个历史版本（before image / 中间版本）
      std::vector<UndoLog> applied_logs;
      auto link = undo_link;
      while (link.has_value() && link->IsValid()) {
        auto log_opt = GetUndoLogOptional(*link);
        if (!log_opt.has_value()) {
          break;
        }
        const auto &log = *log_opt;
        applied_logs.push_back(log);

        auto reconstructed = ReconstructTuple(&schema, base_tuple, meta, applied_logs);
        if (reconstructed.has_value() && matches_predicates(*reconstructed, schema, preds)) {
          return false;
        }
        if (log.ts_ <= read_ts) {
          break;
        }
        link = log.prev_version_;
      }
    }
  }

  return true;
}

/**
 * 提交一个事务。
 * @param txn 要提交的事务；其生命周期由 TransactionManager 管理，无需手动 delete
 */
auto TransactionManager::Commit(Transaction *txn) -> bool {
  std::unique_lock<std::mutex> commit_lck(commit_mutex_);

  // TODO(P4): 在此处获取 commit_ts！
  auto commit_ts = last_commit_ts_.load() + 1;
  if (txn->state_ != TransactionState::RUNNING) {
    throw Exception("txn not in running state");
  }

  if (txn->GetIsolationLevel() == IsolationLevel::SERIALIZABLE) {
    if (!VerifyTxn(txn)) {
      commit_lck.unlock();
      Abort(txn);
      return false;
    }
  }

  // 遍历本事务的写集合，把改过的所有行的时间戳从临时时间戳正式更新为 commit_ts
  for (const auto &[table_oid, rids] : txn->GetWriteSets()) {
    auto table_info = catalog_->GetTable(table_oid);
    for (const auto &rid : rids) {
      auto meta = table_info->table_->GetTupleMeta(rid);
      meta.ts_ = commit_ts;
      table_info->table_->UpdateTupleMeta(meta, rid);
    }
  }

  std::unique_lock<std::shared_mutex> lck(txn_map_mutex_);

  // TODO(P4): 在此处设置 commit_ts 并更新 last_commit_ts_。
  txn->commit_ts_ = commit_ts;
  last_commit_ts_.store(commit_ts);

  txn->state_ = TransactionState::COMMITTED;
  running_txns_.UpdateCommitTs(txn->commit_ts_);
  running_txns_.RemoveTxn(txn->read_ts_);

  return true;
}

/**
 * 中止（Abort）一个事务。
 * @param txn 要中止的事务；其生命周期由 TransactionManager 管理，无需手动 delete
 */
void TransactionManager::Abort(Transaction *txn) {
  if (txn->state_ != TransactionState::RUNNING && txn->state_ != TransactionState::TAINTED) {
    throw Exception("txn not in running / tainted state");
  }

  for (const auto &[table_oid, rids] : txn->GetWriteSets()) {
    auto table_info = catalog_->GetTable(table_oid);
    auto *table = table_info->table_.get();
    for (const auto &rid : rids) {
      auto [meta, tuple, undo_link] = GetTupleAndUndoLink(this, table, rid);
      if (meta.ts_ != txn->GetTransactionTempTs()) {
        continue;
      }

      if (!undo_link.has_value() || !undo_link->IsValid()) {
        // 本事务插入的新行没有历史版本。
        UpdateTupleAndUndoLink(this, rid, std::nullopt, table, txn, TupleMeta{0, true}, tuple);
        continue;
      }

      BUSTUB_ASSERT(undo_link->prev_txn_ == txn->GetTransactionId(), "undo log should belong to current txn");
      const auto undo_log = txn->GetUndoLog(undo_link->prev_log_idx_);
      const auto restored_tuple = ReconstructTuple(&table_info->schema_, tuple, meta, {undo_log});
      const auto prev_link = undo_log.prev_version_.IsValid() ? std::optional{undo_log.prev_version_} : std::nullopt;
      UpdateTupleAndUndoLink(this, rid, prev_link, table, txn, TupleMeta{undo_log.ts_, undo_log.is_deleted_},
                             restored_tuple.has_value() ? *restored_tuple : tuple);
    }
  }

  std::unique_lock<std::shared_mutex> lck(txn_map_mutex_);
  txn->state_ = TransactionState::ABORTED;
  running_txns_.RemoveTxn(txn->read_ts_);
}

/** @brief Stop-the-world 垃圾回收（GC）。仅在所有事务都不访问 TableHeap 时才会被调用。 */
void TransactionManager::GarbageCollection() {
  const auto watermark = GetWatermark();
  std::unordered_set<txn_id_t> retained_txns;

  for (const auto &table_name : catalog_->GetTableNames()) {
    auto table_info = catalog_->GetTable(table_name);
    auto &table = *table_info->table_;
    for (auto iter = table.MakeIterator(); !iter.IsEnd(); ++iter) {
      const auto rid = iter.GetRID();
      if (table.GetTupleMeta(rid).ts_ <= watermark) {
        continue;
      }

      for (auto link = GetUndoLink(rid); link.has_value() && link->IsValid();) {
        const auto undo_log = GetUndoLog(*link);
        retained_txns.insert(link->prev_txn_);
        // 第一条达到 watermark 的日志也必须保留，快照需要应用它才能重建该版本。
        if (undo_log.ts_ <= watermark) {
          break;
        }
        link = undo_log.prev_version_;
      }
    }
  }

  for (auto iter = txn_map_.begin(); iter != txn_map_.end();) {
    const auto state = iter->second->GetTransactionState();
    if ((state == TransactionState::COMMITTED || state == TransactionState::ABORTED) &&
        retained_txns.count(iter->first) == 0) {
      iter = txn_map_.erase(iter);
    } else {
      ++iter;
    }
  }
}

}  // namespace bustub
