//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// transaction_manager.cpp
//
// Identification: src/concurrency/transaction_manager.cpp
//
// Copyright (c) 2015-2019, Carnegie Mellon University Database Group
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

//获取最近的提交时间戳作为当前事务的read时间戳
auto TransactionManager::Begin(IsolationLevel isolation_level) -> Transaction * {
  std::unique_lock<std::shared_mutex> l(txn_map_mutex_);
  auto txn_id = next_txn_id_++;
  auto txn = std::make_unique<Transaction>(txn_id, isolation_level);
  auto *txn_ref = txn.get();
  txn_map_.insert(std::make_pair(txn_id, std::move(txn)));

  // TODO(fall2023): set the timestamps here. Watermark updated below.
  txn_ref->read_ts_=last_commit_ts_.load();
}

auto TransactionManager::VerifyTxn(Transaction *txn) -> bool {
  
}

//事务完成后要提交
//事务处理了一些tuple，被保存在write_set_里
//这些tuple的历史变化被记录在某些事务的undologs数组里面，通过undolink查看（指向前面版本在哪个事务undologs的哪个下标里装着）
//1根据writeset里的内容，更新tableheap里的tuple的meta
//2修改这个事务的状态和commit时间戳
//3更新全局最近commit时间戳
auto TransactionManager::Commit(Transaction *txn) -> bool {
  std::unique_lock<std::mutex> commit_lck(commit_mutex_);

  // TODO(fall2023): acquire commit ts!
  timestamp_t temp_commit_ts = last_commit_ts_.load() + 1;//临时时间戳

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

  // TODO(fall2023): Implement the commit logic!
  const auto& set=txn->GetWriteSets();
  for(auto& [tableId,ridSet]:set){
    TableHeap* table=catalog_->GetTable(tableId)->table_.get();
    for(auto& rid:ridSet){
      auto meta=table->GetTupleMeta(rid);
      meta.ts_=temp_commit_ts;
      table->UpdateTupleMeta(meta,rid);
    }
  }

  std::unique_lock<std::shared_mutex> lck(txn_map_mutex_);

  // TODO(fall2023): set commit timestamp + update last committed timestamp here.
  txn->commit_ts_=temp_commit_ts;
  //先提交再更新最近一次提交时间戳
  txn->state_=TransactionState::COMMITTED;
  last_commit_ts_=temp_commit_ts;

  running_txns_.UpdateCommitTs(temp_commit_ts);
  running_txns_.RemoveTxn(txn->GetReadTs());
}

void TransactionManager::Abort(Transaction *txn) {
  if (txn->state_ != TransactionState::RUNNING && txn->state_ != TransactionState::TAINTED) {
    throw Exception("txn not in running / tainted state");
  }

  // TODO(fall2023): Implement the abort logic!
}

//就是要判断哪些事务的 UndoLog 已经不再被任何活跃事务需要，然后把这些事务从 txn_map_ 中删除，释放它们占用的历史数据。
void TransactionManager::GarbageCollection() { 
  std::unordered_set<txn_id_t> set;//收集需要支持watermark的undolog所属事务id
  auto readTs=GetWatermark();

  //遍历所有tuple
  for(auto tableName:catalog_->GetTableNames()){
    auto tableInfo=catalog_->GetTable(tableName);
    auto tableHeap=tableInfo->table_.get();
    auto iter=tableHeap->MakeIterator();

    while(!iter.IsEnd()){
      auto [meta,tuple]=iter.GetTuple();
      if(meta.ts_>readTs){
        auto rid=iter.GetRID();

        auto undoLinkOpt=GetUndoLink(rid);
        if(undoLinkOpt.has_value()){
          auto undoLink=*undoLinkOpt;

          while((undoLink).prev_txn_!=INVALID_TXN_ID){
            auto undoLog=GetUndoLog(undoLink);
            auto transId=undoLink.prev_txn_;
            
            set.insert(transId);
            if(undoLog.ts_<=readTs){
              break;
            }
            undoLink=undoLog.prev_version_;
          }

        }  
      }
      
      ++iter;     
    }
  }

  std::unique_lock<std::shared_mutex> lock(txn_map_mutex_);
  for(auto it=txn_map_.begin();it!=txn_map_.end();){
    auto transId=it->first;
    auto trans=it->second.get();
    if(set.find(transId)==set.end()&&(trans->GetTransactionState()==TransactionState::ABORTED||trans->GetTransactionState()==TransactionState::COMMITTED)){
      //不在set里的就是要处理的事务id
      it=txn_map_.erase(it);
    }else{
      ++it;
    }
  }

  //一个容易忽略的细节：GC 删除 Transaction 后，可能留下指向其 UndoLog 的旧 prev_version_。Fall 2023 明确允许这些悬空链接存在，因为正常的历史读取会在 watermark 边界停止，不会继续访问它们。
  //调用 GC 时，所有事务都处于暂停状态，所以不需要过度考虑 GC 期间的并发竞争
}

}  // namespace bustub
