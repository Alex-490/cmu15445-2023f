//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// update_executor.cpp
//
// Identification: src/execution/update_executor.cpp
//
// Copyright (c) 2015-2021, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//
#include <memory>
#include <optional>
#include <vector>

#include "execution/executors/update_executor.h"
#include "execution/execution_common.h"

namespace bustub {

UpdateExecutor::UpdateExecutor(ExecutorContext *exec_ctx, const UpdatePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx) ,plan_(plan),child_executor_(std::move(child_executor)){
  // As of Fall 2022, you DON'T need to implement update executor to have perfect score in project 3 / project 4.
}

void UpdateExecutor::Init() {
  child_executor_->Init();

  table_info_=exec_ctx_->GetCatalog()->GetTable(plan_->GetTableOid());
  tableHeap_=table_info_->table_.get();
  tm_=exec_ctx_->GetTransactionManager();
  trans_=exec_ctx_->GetTransaction();
  is_called_=false;

  Tuple oldTuple;
  RID oldRID;
  while(child_executor_->Next(&oldTuple,&oldRID)){
    data_.emplace_back(oldTuple,oldRID);
  }
  data_.clear();
}

/*
	                    P3	                              P4
Update	    删除旧 Tuple，再插入新 Tuple	    原地更新 Tuple，同时保存旧版本到 UndoLog
Delete	      将 Tuple 标记为删除	            标记删除，同时保存旧版本到 UndoLog
版本管理	    不涉及 MVCC 版本链	              维护 UndoLog 和 Version Link
Write Set	  不涉及事务 Write Set	                  记录修改过的 RID
*/

//因为p4原地修改tuple，所以不存在新的rid
//修改起效的过程：
//原地修改tuple，
//commit()遍历事务的writeset，将对应的tuplemeta的临时时间戳改为正式时间戳
auto UpdateExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  if(is_called_)  return false;

  int32_t cnt=0;

  for(const auto& pair:data_){
    Tuple oldTuple=pair.first;
    RID oldRid=pair.second;
    auto oldMeta=tableHeap_->GetTupleMeta(oldRid);

    //用旧tuple生成新tuple
    std::vector<Value> v;
    for(const auto &expr:plan_->target_expressions_){
      v.emplace_back(expr->Evaluate(&oldTuple,table_info_->schema_));
    }
    Tuple newTuple{v,&table_info_->schema_};

    //如果原tuple也是此事务此次(tempts一样)处理的
    if(oldMeta.ts_==trans_->GetTransactionTempTs()){
      //原tuple刚刚也是被此事务此次修改的
      auto link=tm_->GetUndoLink(oldRid);
      if(link.has_value()){
        //属于当前事务
        if(link->prev_txn_==trans_->GetTransactionId()){//那前面if里面的东西又有什么意义呢？
          //按值传回在副本内部更新
          auto log=tm_->GetUndoLog(*link);
          updateUndolog(log,oldTuple,newTuple,false,child_executor_->GetOutputSchema());

          //替换原undolog
          trans_->ModifyUndoLog(link->prev_log_idx_,log);
        }
      }
    }else{
      //原tuple是别的事务产生的
      //检查写写冲突：Tuple正在被修改+tuple已被提交且时间戳大于此事务的read（可见）时间戳
      if(oldMeta.ts_>=TXN_START_ID||oldMeta.ts_>trans_->GetReadTs()){
        trans_->SetTainted();
        throw ExecutionException("write-write conflict");//发生了写写冲突
      }

      //制作undolog并添加到事务undologs里
      auto undoLog=makeUndolog(oldTuple,newTuple,table_info_->schema_,&oldRid,tm_,false,oldMeta.ts_);
      if(!undoLog.has_value()){
        throw ExecutionException("failed to generate undo log");
      }
      //插入获得的新版本链头结点
      auto newUndoLink=trans_->AppendUndoLog(*undoLog);

      //这个最新的undolink(版本链头)更新到transactionmanager里面
      tm_->UpdateUndoLink(oldRid,newUndoLink,nullptr);//最后的nullptr表示不执行额外的check
    }

    //修改tuplemeta的信息
    oldMeta.ts_=trans_->GetTransactionTempTs();
    oldMeta.is_deleted_=false;

    //原地替换
    if(tableHeap_->UpdateTupleInPlace(oldMeta,newTuple,oldRid,nullptr)){
      ++cnt;
      trans_->AppendWriteSet(table_info_->oid_,oldRid);
    }
  }

  is_called_=true;
  std::vector<Value> vet{Value{TypeId::INTEGER,cnt}};
  *tuple=Tuple{vet,&GetOutputSchema()};
  return true;
}

}  // namespace bustub
