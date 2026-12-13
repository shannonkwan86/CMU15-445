//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// execution_common.cpp
//
// Identification: src/execution/execution_common.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/execution_common.h"

#include "catalog/catalog.h"
#include "common/config.h"
#include "common/macros.h"
#include "concurrency/transaction_manager.h"
#include "fmt/core.h"
#include "storage/table/table_heap.h"
#include "type/value_factory.h"

namespace bustub {

TupleComparator::TupleComparator(std::vector<OrderBy> order_bys) : order_bys_(std::move(order_bys)) {}

/** TODO(P3): 实现比较方法 */
auto TupleComparator::operator()(const SortEntry &entry_a, const SortEntry &entry_b) const -> bool {
  for (size_t i = 0; i < order_bys_.size(); ++i) {
    const auto &[order_type, null_type, expr] = order_bys_[i];
    const auto &va = entry_a.first[i];
    const auto &vb = entry_b.first[i];

    const bool a_null = va.IsNull();
    const bool b_null = vb.IsNull();
    if (a_null && b_null) {
      continue;
    }
    if (a_null || b_null) {
      const bool nulls_first = (null_type == OrderByNullType::NULLS_FIRST) ||
                               (null_type == OrderByNullType::DEFAULT && order_type != OrderByType::DESC);
      return nulls_first ? a_null : b_null;
    }

    if (va.CompareEquals(vb) == CmpBool::CmpTrue) {
      continue;
    }
    if (order_type == OrderByType::DESC) {
      return va.CompareGreaterThan(vb) == CmpBool::CmpTrue;
    }
    return va.CompareLessThan(vb) == CmpBool::CmpTrue;
  }
  return false;
}

/**
 * 根据 ORDER BY 表达式为 Tuple 生成排序键（SortKey）。
 *
 * TODO(P3): 实现此方法。
 */
auto GenerateSortKey(const Tuple &tuple, const std::vector<OrderBy> &order_bys, const Schema &schema) -> SortKey {
  SortKey key;
  key.reserve(order_bys.size());
  for (const auto &[order_type, null_type, expr] : order_bys) {
    key.push_back(expr->Evaluate(&tuple, schema));
  }
  return key;
}

/**
 * 以上是 P3 所需的全部内容。
 * 本文件其余部分属于 P4，做 P3 时可先忽略。
 */

/**
 * @brief 从 base_tuple 出发，依次应用给定的 undo_logs 重建历史版本的 Tuple。
 * 无论时间戳如何，undo_logs 中的所有日志都会被依次应用。
 *
 * @param schema base_tuple 及返回 Tuple 的 Schema。
 * @param base_tuple 作为重建起点的基础 Tuple。
 * @param base_meta base_tuple 的元数据（TupleMeta）。
 * @param undo_logs 重建过程中需要应用的 UndoLog 列表，队首（front）最先应用。
 * @return 重建后的可选 Tuple；如果最终结果为已删除状态，返回 std::nullopt。
 */
auto ReconstructTuple(const Schema *schema, const Tuple &base_tuple, const TupleMeta &base_meta,
                      const std::vector<UndoLog> &undo_logs) -> std::optional<Tuple> {
  const auto col_cnt = schema->GetColumnCount();
  bool is_deleted = base_meta.is_deleted_;
  const bool empty_tombstone = is_deleted && base_tuple.GetLength() == 0;

  // 1. 先把 TableHeap 里最新版本的所有列拆出来作为底稿
  std::vector<Value> values;
  values.reserve(col_cnt);
  for (uint32_t i = 0; i < col_cnt; ++i) {
    values.push_back(empty_tombstone ? ValueFactory::GetNullValueByType(schema->GetColumn(i).GetType())
                                     : base_tuple.GetValue(schema, i));
  }

  // 2. 从新到旧依次应用每条 UndoLog（相当于一路按 Ctrl+Z 回滚）
  for (const auto &log : undo_logs) {
    if (log.is_deleted_) {
      is_deleted = true;
      continue;
    }

    is_deleted = false;
    // 拼出这条 UndoLog 对应的瘦身版局部 Schema
    std::vector<Column> partial_cols;
    for (uint32_t i = 0; i < col_cnt; ++i) {
      if (log.modified_fields_[i]) {
        partial_cols.push_back(schema->GetColumn(i));
      }
    }
    Schema partial_schema(partial_cols);

    // 双下标对齐，把改过的列覆写回 values
    uint32_t partial_idx = 0;
    for (uint32_t i = 0; i < col_cnt; ++i) {
      if (log.modified_fields_[i]) {
        values[i] = log.tuple_.GetValue(&partial_schema, partial_idx++);
      }
    }
  }

  // 3. 如果最终处于删除状态返回 nullopt，否则用完整 schema 打包返回
  if (is_deleted) {
    return std::nullopt;
  }

  Tuple result(values, schema);
  result.SetRid(base_tuple.GetRid());
  return result;
}

/**
 * @brief 收集足以按当前事务视角重建 Tuple 的 UndoLog 序列。
 *
 * @param rid 该 Tuple 的 RID。
 * @param base_meta base_tuple 的元数据（TupleMeta）。
 * @param base_tuple 基础 Tuple。
 * @param undo_link 指向最新一条 UndoLog 的链接。
 * @param txn 当前事务。
 * @param txn_mgr 事务管理器（TransactionManager）。
 * @return 传给 ReconstructTuple() 的可选 UndoLog 列表；如果该 Tuple 在该时间点尚不存在，返回 std::nullopt。
 */
auto CollectUndoLogs(RID rid, const TupleMeta &base_meta, const Tuple &base_tuple, std::optional<UndoLink> undo_link,
                     Transaction *txn, TransactionManager *txn_mgr) -> std::optional<std::vector<UndoLog>> {
  const auto read_ts = txn->GetReadTs();
  const auto temp_ts = txn->GetTransactionTempTs();

  // 1. 最新数据已提交且不晚于当前快照，或是当前事务自己的未提交修改：直接可见，无需回滚
  if (base_meta.ts_ <= read_ts || base_meta.ts_ == temp_ts) {
    return std::vector<UndoLog>{};
  }

  // 2. 最新数据太新或被其他未提交事务修改：沿版本指针逐条收集 UndoLog
  std::vector<UndoLog> undo_logs;
  auto link = undo_link;
  while (link.has_value() && link->IsValid()) {
    auto log_opt = txn_mgr->GetUndoLogOptional(*link);
    if (!log_opt.has_value()) {
      return std::nullopt;
    }
    undo_logs.push_back(*log_opt);
    // 找到第一条 ts <= read_ts 的历史版本，说明已回滚到当前快照之内，立刻停止
    if (log_opt->ts_ <= read_ts) {
      return undo_logs;
    }
    link = log_opt->prev_version_;
  }

  // 3. 指针走到尽头仍未遇到 ts <= read_ts 的版本：该行在当前快照时间点尚不存在
  return std::nullopt;
}

/**
 * @brief 当事务首次尝试修改某条 Tuple 时，生成一条新的 UndoLog。
 *
 * @param schema 表的 Schema。
 * @param base_tuple 更新前从 TableHeap 读取的基础 Tuple；如果原 Tuple 处于删除状态，则为 nullptr。
 * @param target_tuple 更新后的目标 Tuple；如果本次操作是删除，则为 nullptr。
 * @param ts 原 base_tuple 的时间戳。
 * @param prev_version 指向该 Tuple 原先最新一条 UndoLog 的链接。
 * @return 生成的新 UndoLog。
 */
auto GenerateNewUndoLog(const Schema *schema, const Tuple *base_tuple, const Tuple *target_tuple, timestamp_t ts,
                        UndoLink prev_version) -> UndoLog {
  const auto col_cnt = schema->GetColumnCount();

  // 1. 原行处于已删除态（在已删 RID 上重新插入）：撤销后应回到删除标记
  if (base_tuple == nullptr) {
    return UndoLog{true, std::vector<bool>(col_cnt, false), Tuple{}, ts, prev_version};
  }

  // 2. 本次是删除操作：需要完整保存原行所有列，以便后续重建
  if (target_tuple == nullptr) {
    return UndoLog{false, std::vector<bool>(col_cnt, true), *base_tuple, ts, prev_version};
  }

  // 3. 普通更新：逐列对比，只记录值发生变化的列在 base_tuple 中的旧值
  std::vector<bool> modified_fields(col_cnt, false);
  std::vector<Column> undo_cols;
  std::vector<Value> undo_values;

  for (uint32_t i = 0; i < col_cnt; ++i) {
    auto old_val = base_tuple->GetValue(schema, i);
    auto new_val = target_tuple->GetValue(schema, i);
    if (!old_val.CompareExactlyEquals(new_val)) {
      modified_fields[i] = true;
      undo_cols.push_back(schema->GetColumn(i));
      undo_values.push_back(std::move(old_val));
    }
  }

  Schema undo_schema(undo_cols);
  return UndoLog{false, std::move(modified_fields), Tuple{undo_values, &undo_schema}, ts, prev_version};
}

/**
 * @brief 当该 Tuple 已被当前事务修改过一次时，生成更新后的 UndoLog 以替换原有那条。
 *
 * @param schema 表的 Schema。
 * @param base_tuple 本次更新前从 TableHeap 读取的基础 Tuple；如果当前处于删除状态，则为 nullptr。
 * @param target_tuple 本次更新后的目标 Tuple；如果本次操作是删除，则为 nullptr。
 * @param log 原有的 UndoLog。
 * @return 更新后的 UndoLog。
 */
auto GenerateUpdatedUndoLog(const Schema *schema, const Tuple *base_tuple, const Tuple *target_tuple,
                            const UndoLog &log) -> UndoLog {
  // 1. 如果本事务开始修改前这行就是已删除态，撤销后永远仍是删除态，直接返回原日志
  if (log.is_deleted_) {
    return log;
  }

  const auto col_cnt = schema->GetColumnCount();

  // 2. 拼出原 UndoLog 的局部 Schema，用于读取其中已保存的原始旧值
  std::vector<Column> old_cols;
  for (uint32_t i = 0; i < col_cnt; ++i) {
    if (log.modified_fields_[i]) {
      old_cols.push_back(schema->GetColumn(i));
    }
  }
  Schema old_schema(old_cols);

  // 3. 按“只增不减”合并：已记录过的列保留原旧值，未记录过且本次发生变化的列从 base_tuple 补录
  std::vector<bool> new_modified(col_cnt, false);
  std::vector<Column> new_cols;
  std::vector<Value> new_values;
  uint32_t old_partial_idx = 0;

  for (uint32_t i = 0; i < col_cnt; ++i) {
    if (log.modified_fields_[i]) {
      new_modified[i] = true;
      new_cols.push_back(schema->GetColumn(i));
      new_values.push_back(log.tuple_.GetValue(&old_schema, old_partial_idx++));
    } else if (base_tuple != nullptr) {
      auto old_val = base_tuple->GetValue(schema, i);
      bool changed = (target_tuple == nullptr) || !old_val.CompareExactlyEquals(target_tuple->GetValue(schema, i));
      if (changed) {
        new_modified[i] = true;
        new_cols.push_back(schema->GetColumn(i));
        new_values.push_back(std::move(old_val));
      }
    }
  }

  Schema new_schema(new_cols);
  return UndoLog{false, std::move(new_modified), Tuple{new_values, &new_schema}, log.ts_, log.prev_version_};
}

/**
 * @brief 判断对一个版本的写操作是否为写写冲突。
 *
 * 只有三种情况不算冲突：
 * - 版本本来就归本事务（带着本事务的临时时间戳）—— 自修改；
 * - 版本是已提交的，且不晚于本事务快照（`ts_ <= read_ts`）；
 * - 版本是 `ts_ = 0` 的“从未真正存在”的行（本事务插入又删除）。
 */
auto IsWriteWriteConflict(const TupleMeta &meta, Transaction *txn) -> bool {
  // 1. 版本归本事务管：自修改不算冲突
  if (meta.ts_ == txn->GetTransactionTempTs()) {
    return false;
  }
  // 2. 版本带着某个未提交事务的临时时间戳：别的活事务正在改这一行
  if (meta.ts_ >= TXN_START_ID) {
    return true;
  }
  // 3. 已提交版本比我快照更新：我 begin 之后有别人提交过修改，我看到的已经是旧数据
  return meta.ts_ > txn->GetReadTs();
}

/**
 * @brief 以 MVCC 语义修改一条 Tuple：更新或删除都走这里。
 */
auto Modify(TransactionManager *txn_mgr, Transaction *txn, const TableInfo *table_info, RID rid,
            std::optional<Tuple> target_tuple) -> bool {
  auto *table_heap = table_info->table_.get();
  const auto &schema = table_info->schema_;
  // 删除时没有目标 Tuple，用空指针区分“更新”与“删除”
  const Tuple *target = target_tuple.has_value() ? &*target_tuple : nullptr;

  // 1. 原子地取出这一行的物理内容与版本链头
  auto [meta, base_tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_heap, rid);

  // 2. 写写冲突检查：冲突时一行数据都不动，交给调用方把事务标记成 TAINTED
  if (IsWriteWriteConflict(meta, txn)) {
    return false;
  }

  // 3. 已删除的版本对上层来说是“没有基础行”，生成 undo log 时用 nullptr 表示
  const Tuple *base = meta.is_deleted_ ? nullptr : &base_tuple;
  std::optional<UndoLink> new_undo_link;

  if (meta.ts_ == txn->GetTransactionTempTs()) {
    // 3a. 自修改：这一行已经归本事务管
    if (undo_link.has_value() && undo_link->IsValid()) {
      // 本事务已经改过它 → 把本次变化合并进已有那条 undo log，保证一个 RID 只有一条
      BUSTUB_ASSERT(undo_link->prev_txn_ == txn->GetTransactionId(), "undo log should belong to current txn");
      auto old_log = txn->GetUndoLog(undo_link->prev_log_idx_);
      txn->ModifyUndoLog(undo_link->prev_log_idx_, GenerateUpdatedUndoLog(&schema, base, target, old_log));
      new_undo_link = undo_link;
    }
    // 没有 undo log：这行是本事务自己插入的，从未对外可见，不用留旧值
  } else {
    // 3b. 本事务第一次改这一行：把旧值抄成一条新 undo log，挂到链头
    auto prev_version = undo_link.value_or(UndoLink{});
    new_undo_link = txn->AppendUndoLog(GenerateNewUndoLog(&schema, base, target, meta.ts_, prev_version));
  }

  // 4. 写回堆表：内容就地改成新值（删除则保留原内容），时间戳换成本事务的临时戳
  TupleMeta new_meta{txn->GetTransactionTempTs(), target == nullptr};
  const Tuple &new_tuple = target == nullptr ? base_tuple : *target;
  // check 在页写锁内再次确认期间没有别人动过这一行
  const auto expected_ts = meta.ts_;
  const auto expected_deleted = meta.is_deleted_;
  const bool updated = UpdateTupleAndUndoLink(
      txn_mgr, rid, new_undo_link, table_heap, txn, new_meta, new_tuple,
      [expected_ts, expected_deleted](const TupleMeta &cur_meta, const Tuple &, RID, std::optional<UndoLink>) {
        return cur_meta.ts_ == expected_ts && cur_meta.is_deleted_ == expected_deleted;
      });
  if (!updated) {
    return false;
  }

  // 5. 记进写集合：提交时统一把临时时间戳升级成 commit_ts，别人这时才看得见
  txn->AppendWriteSet(table_info->oid_, rid);
  return true;
}

auto InsertTupleWithIndex(TransactionManager *txn_mgr, Transaction *txn, const TableInfo *table_info,
                          const std::vector<std::shared_ptr<IndexInfo>> &indexes, const Tuple &tuple)
    -> std::optional<RID> {
  auto *table_heap = table_info->table_.get();
  const auto &schema = table_info->schema_;

  // 1. 查找主键索引（每张表最多只有一个 is_primary_key_ 索引）
  std::shared_ptr<IndexInfo> pk_index;
  for (const auto &index_info : indexes) {
    if (index_info->is_primary_key_) {
      pk_index = index_info;
      break;
    }
  }

  // 2. 有主键索引时，先查该主键是否已存在
  if (pk_index != nullptr) {
    auto pk_key = tuple.KeyFromTuple(schema, pk_index->key_schema_, pk_index->index_->GetKeyAttrs());
    std::vector<RID> matched_rids;
    pk_index->index_->ScanKey(pk_key, &matched_rids, txn);

    if (!matched_rids.empty()) {
      const auto existing_rid = matched_rids[0];
      auto [meta, base_tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_heap, existing_rid);
      // 2a. 主键对应的行还活着 → 违反唯一性约束
      if (!meta.is_deleted_) {
        return std::nullopt;
      }
      // 2b. 主键对应的行已被删除 → 原地复用旧 RID 复活（含写写冲突检查与删除态 UndoLog 维护）
      if (!Modify(txn_mgr, txn, table_info, existing_rid, tuple)) {
        return std::nullopt;
      }
      for (const auto &index_info : indexes) {
        if (index_info->is_primary_key_) {
          continue;
        }
        auto key = tuple.KeyFromTuple(schema, index_info->key_schema_, index_info->index_->GetKeyAttrs());
        index_info->index_->InsertEntry(key, existing_rid, txn);
      }
      return existing_rid;
    }

    // 2c. 主键不在索引中：先插堆表再插主键索引；若并发插入撞键（InsertEntry 返回 false）则判冲突
    auto new_rid = table_heap->InsertTuple(TupleMeta{txn->GetTransactionTempTs(), false}, tuple);
    if (!new_rid.has_value()) {
      return std::nullopt;
    }
    txn->AppendWriteSet(table_info->oid_, *new_rid);

    if (!pk_index->index_->InsertEntry(pk_key, *new_rid, txn)) {
      return std::nullopt;
    }
    for (const auto &index_info : indexes) {
      if (index_info->is_primary_key_) {
        continue;
      }
      auto key = tuple.KeyFromTuple(schema, index_info->key_schema_, index_info->index_->GetKeyAttrs());
      index_info->index_->InsertEntry(key, *new_rid, txn);
    }
    return new_rid;
  }

  // 3. 无主键索引：直接插堆表并同步普通二级索引
  auto new_rid = table_heap->InsertTuple(TupleMeta{txn->GetTransactionTempTs(), false}, tuple);
  if (!new_rid.has_value()) {
    return std::nullopt;
  }
  txn->AppendWriteSet(table_info->oid_, *new_rid);
  for (const auto &index_info : indexes) {
    auto key = tuple.KeyFromTuple(schema, index_info->key_schema_, index_info->index_->GetKeyAttrs());
    index_info->index_->InsertEntry(key, *new_rid, txn);
  }
  return new_rid;
}

void TxnMgrDbg(const std::string &info, TransactionManager *txn_mgr, const TableInfo *table_info,
               TableHeap *table_heap) {
  // 日志打印一律输出到 stderr
  fmt::println(stderr, "debug_hook: {}", info);

  const auto &schema = table_info->schema_;
  const auto col_cnt = schema.GetColumnCount();

  for (auto iter = table_heap->MakeEagerIterator(); !iter.IsEnd(); ++iter) {
    auto rid = iter.GetRID();
    auto [meta, tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_heap, rid);

    // 格式化时间戳：未提交显示 txnX，已提交显示数字
    std::string ts_str =
        meta.ts_ >= TXN_START_ID ? fmt::format("txn{}", meta.ts_ ^ TXN_START_ID) : fmt::format("{}", meta.ts_);
    std::string del_str = meta.is_deleted_ ? " <del marker>" : "";
    fmt::println(stderr, "RID={}/{} ts={}{} tuple={}", rid.GetPageId(), rid.GetSlotNum(), ts_str, del_str,
                 tuple.ToString(&schema));

    // 沿版本指针打印整条 UndoLog 链
    auto link = undo_link;
    while (link.has_value() && link->IsValid()) {
      auto log_opt = txn_mgr->GetUndoLogOptional(*link);
      if (!log_opt.has_value()) {
        fmt::println(stderr, "  txn{}@{} <gc'd>", link->prev_txn_ ^ TXN_START_ID, link->prev_log_idx_);
        break;
      }
      const auto &log = *log_opt;
      if (log.is_deleted_) {
        fmt::println(stderr, "  txn{}@{} <del> ts={}", link->prev_txn_ ^ TXN_START_ID, link->prev_log_idx_, log.ts_);
      } else {
        std::vector<Column> partial_cols;
        for (uint32_t i = 0; i < col_cnt; ++i) {
          if (log.modified_fields_[i]) {
            partial_cols.push_back(schema.GetColumn(i));
          }
        }
        Schema partial_schema(partial_cols);
        std::string vals = "(";
        uint32_t partial_idx = 0;
        for (uint32_t i = 0; i < col_cnt; ++i) {
          if (i > 0) {
            vals += ", ";
          }
          if (log.modified_fields_[i]) {
            vals += log.tuple_.GetValue(&partial_schema, partial_idx++).ToString();
          } else {
            vals += "_";
          }
        }
        vals += ")";
        fmt::println(stderr, "  txn{}@{} {} ts={}", link->prev_txn_ ^ TXN_START_ID, link->prev_log_idx_, vals, log.ts_);
      }
      link = log.prev_version_;
    }
  }
}

}  // namespace bustub
