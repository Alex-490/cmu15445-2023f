//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// delete_executor.cpp
//
// Identification: src/execution/delete_executor.cpp
//
// Copyright (c) 2015-2021, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <memory>

#include "execution/executors/delete_executor.h"
#include "execution/execution_common.h"

namespace bustub {

DeleteExecutor::DeleteExecutor(ExecutorContext *exec_ctx, const DeletePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx) ,plan_(plan),child_executor_(std::move(child_executor)){}

void DeleteExecutor::Init() {
    child_executor_->Init();
    is_called_=false;
    auto tableInfo=exec_ctx_->GetCatalog()->GetTable(plan_->GetTableOid());
    tableHeap_=tableInfo->table_.get();
    trans_=exec_ctx_->GetTransaction();
    tm_=exec_ctx_->GetTransactionManager();
    readTs_=trans_->GetReadTs();
}

/*
从 child 获取 oldTuple 和 oldRID
              |
              v
      获取 oldMeta
              |
              v
       是否自己的修改？
         /          \
       是            否
       |             |
       v             v
   检查 UndoLink   检查 WW Conflict
       |             |
       v             v
  是否自己插入？   生成完整 UndoLog
    /     \           |
   是      否          v
   |       |       AppendUndoLog
   |       |           |
   |       |       更新 Version Link
   |       |
   +-------+
       |
       v
  设置 is_deleted = true
       |
       v
  UpdateTupleMeta
       |
       v
  AppendWriteSet
       |
       v
     cnt++
*/
auto DeleteExecutor::Next(Tuple *tuple, RID *rid) -> bool {
    if(is_called_)  return false;

    //从child里面获取目标RID，将tableheap里面对应tuple的meta里的is_deleted_改为true
    RID oldRid;
    Tuple oldTuple;
    int32_t cnt=0;

    while(child_executor_->Next(&oldTuple,&oldRid)){
        auto oldMeta=tableHeap_->GetTupleMeta(oldRid);
        
        //如果原tuple也是此事务此次(tempts一样)处理的
        if(oldMeta.ts_==trans_->GetTransactionTempTs()){
            //增删改（查）
            //insert，delete，update
            //遇到了前面就被此事务处理过的，可能时insert或者delete或者时update
            //如果是insert不需要生成undolog，因为tuple是因为此事务被插入，那么此事务后续无论怎么操作事务结束后此tuple都将视作依次插入
            //如果时delete，无视
            //如果是update，修改原undolog
            auto undolink=tm_->GetUndoLink(oldRid);
            if(undolink.has_value()){
                // 已有历史版本应该属于当前事务
                if(undolink->prev_txn_ != trans_->GetTransactionId()){
                    throw ExecutionException("unexpected undo link");
                }
                
                auto undolog=tm_->GetUndoLog(*undolink);
                updateUndolog(undolog,oldTuple,oldTuple,true,child_executor_->GetOutputSchema());
            }
        }
        
        //如果原tuple是别的事务处理的得到的
        else{
            //检查写写冲突：要么是别的事务正在处理，要么是原tuple的最近版本时间戳比此事务的readts还要新
            if(oldMeta.ts_>=TXN_START_ID||oldMeta.ts_>readTs_){
                trans_->SetTainted();
                throw ExecutionException("write write conflict");
            }

            //制作undolog（包括tuple变化（tuples_+modifiled）,prevlink,），把undolog挂到版本
            auto undolog=makeUndolog(oldTuple,oldTuple,child_executor_->GetOutputSchema(),&oldRid,tm_,true,oldMeta.ts_);
            if(!undolog.has_value()){

            }
            UndoLink newUndoLink=trans_->AppendUndoLog(*undolog);

            // //版本链更新
            // //版本链的第一个undolink不存在于某个undolog里面，而是通过transactionmanager找来的
            // struct  ;
            // newUndoLink.prev_txn_=trans_->GetTransactionId();
            // newUndoLink.prev_log_idx_=static_cast<int>(trans_->GetUndoLogNum()-1);

            //这个最新的undolink(版本链头)更新到transactionmanager里面
            tm_->UpdateUndoLink(oldRid,newUndoLink,nullptr);//最后的nullptr表示不执行额外的check
        }

        oldMeta.is_deleted_=true;
        oldMeta.ts_=trans_->GetTransactionTempTs();//在commit里面正式变成事务提交的时间戳
        tableHeap_->UpdateTupleMeta(oldMeta,oldRid);//因为是删除所以不需要原地替换
        
        ++cnt;
        trans_->AppendWriteSet(plan_->GetTableOid(),oldRid);
    }

    is_called_=true;
    std::vector<Value> vet{Value{TypeId::INTEGER,cnt}};
    *tuple=Tuple{vet,&GetOutputSchema()};
    return true;
}

}  // namespace bustub
