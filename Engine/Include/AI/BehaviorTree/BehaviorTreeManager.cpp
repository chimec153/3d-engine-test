#include "BehaviorTreeManager.h"
#include "BTNodeFactory.h"
#include "BTCompositeNode.h"
#include "BTTaskNode.h"
#include "BTDecorator.h"
#include "BTService.h"
#include "BTTask_RunBehavior.h"
#include "BTTask_Wait.h"

namespace Engine
{
    namespace
    {
        BB_TYPE ParseBBType(const std::string& str)
        {
            if (str == "bool")   return BB_TYPE::BOOL;
            if (str == "int")    return BB_TYPE::INT;
            if (str == "float")  return BB_TYPE::FLOAT;
            if (str == "vector") return BB_TYPE::VECTOR;
            if (str == "object") return BB_TYPE::OBJECT;
            if (str == "string") return BB_TYPE::STRING;
            return BB_TYPE::NONE;
        }

        // 엔진이 스스로 아는 노드들. 게임 노드는 REGISTER_BT_NODE 로 붙는다.
        //
        // 매크로가 아니라 함수로 등록하는 것은 정적 초기화 순서 때문이다 —
        // 엔진이 유니티 빌드라 익명 네임스페이스 정적 변수가 서로 섞이고,
        // 그 순서가 맵보다 먼저일지 나중일지 보장이 없다.
        void RegisterBuiltinNodes()
        {
            BTNodeFactory::Register("Selector",       [](){ return static_cast<BTNode*>(new BTComposite_Selector()); });
            BTNodeFactory::Register("Sequence",       [](){ return static_cast<BTNode*>(new BTComposite_Sequence()); });
            BTNodeFactory::Register("SimpleParallel", [](){ return static_cast<BTNode*>(new BTComposite_SimpleParallel()); });
            BTNodeFactory::Register("Blackboard",     [](){ return static_cast<BTNode*>(new BTDecorator_Blackboard()); });
            BTNodeFactory::Register("RunBehavior",    [](){ return static_cast<BTNode*>(new BTTask_RunBehavior()); });
            BTNodeFactory::Register("Wait",           [](){ return static_cast<BTNode*>(new BTTask_Wait()); });
        }
    }

    BehaviorTreeManager& BehaviorTreeManager::Get()
    {
        static BehaviorTreeManager s_tManager;
        return s_tManager;
    }

    BehaviorTreeManager::BehaviorTreeManager()
    {
        RegisterBuiltinNodes();
    }

    std::vector<std::string> BehaviorTreeManager::ListNodeTypes()
    {
        Get();  // 내장 노드 등록을 보장한다
        return BTNodeFactory::ListAll();
    }

    // ---- 에디터가 묻는 것 --------------------------------------------------

    bool BehaviorTreeManager::DescribeNodeType(const std::string& strType, NODE_KIND& eKind,
                                               std::vector<BTNodeProperty>& vecOut)
    {
        Get();  // 내장 노드 등록을 보장한다

        BTNode* pProbe = BTNodeFactory::Create(strType);
        if (!pProbe)
            return false;

        // 데코레이터·서비스를 먼저 본다 — 둘 다 BTAuxiliaryNode 이지만
        // 서로의 파생은 아니라 순서에 걸릴 일은 없고, 읽는 차례가
        // 트리 파일에서 셋이 놓이는 차례와 같아 읽기 좋다.
        if      (dynamic_cast<BTDecorator*>(pProbe))     eKind = NODE_KIND::DECORATOR;
        else if (dynamic_cast<BTService*>(pProbe))       eKind = NODE_KIND::SERVICE;
        else if (dynamic_cast<BTCompositeNode*>(pProbe)) eKind = NODE_KIND::COMPOSITE;
        else if (dynamic_cast<BTTaskNode*>(pProbe))      eKind = NODE_KIND::TASK;
        else                                             eKind = NODE_KIND::UNKNOWN;

        vecOut.clear();
        pProbe->DescribeProperties(vecOut);

        delete pProbe;
        return true;
    }

    std::vector<BehaviorTreeManager::NODE_TYPE> BehaviorTreeManager::ListNodeTypesByKind()
    {
        std::vector<NODE_TYPE> vecOut;

        for (const std::string& strName : ListNodeTypes())
        {
            NODE_TYPE tType;
            tType.strName = strName;

            std::vector<BTNodeProperty> vecProps;
            if (!DescribeNodeType(strName, tType.eKind, vecProps))
                continue;

            vecOut.push_back(std::move(tType));
        }

        return vecOut;
    }

    void BehaviorTreeManager::Clear()
    {
        m_mapTrees.clear();
        m_mapBlackboards.clear();
        m_vecLoading.clear();
    }

    std::string BehaviorTreeManager::ResolvePath(const std::string& strPath) const
    {
        if (m_strRoot.empty())
            return strPath;

        if (!strPath.empty() && (strPath[0] == '/' || strPath[0] == '\\'))
            return m_strRoot + strPath;

        return m_strRoot + "/" + strPath;
    }

    // ---- 블랙보드 ----------------------------------------------------------

    BlackboardData* BehaviorTreeManager::LoadBlackboard(const std::string& strPath,
                                                        std::string& strError)
    {
        auto it = m_mapBlackboards.find(strPath);
        if (it != m_mapBlackboards.end())
            return it->second.get();

        auto pCfg = BTConfig::ParseFile(ResolvePath(strPath), strError);
        if (!pCfg)
            return nullptr;

        // 파일은 키 배열이거나 { "keys": [...] } 중 하나다.
        const BTConfig* pKeys = pCfg->IsArray() ? pCfg.get() : pCfg->Get("keys");
        if (!pKeys || !pKeys->IsArray())
        {
            strError = strPath + ": expected an array of keys";
            return nullptr;
        }

        auto pData = std::make_unique<BlackboardData>();
        for (size_t i = 0; i < pKeys->Size(); ++i)
        {
            const BTConfig* pKey = pKeys->At(i);
            if (!pKey || !pKey->IsObject())
            {
                strError = strPath + ": key " + std::to_string(i) + " is not an object";
                return nullptr;
            }

            const std::string strName = pKey->GetString("key", "");
            const BB_TYPE eType = ParseBBType(pKey->GetString("type", ""));
            if (strName.empty() || eType == BB_TYPE::NONE)
            {
                strError = strPath + ": key " + std::to_string(i) + " needs a name and a valid type";
                return nullptr;
            }

            if (pData->AddKey(strName, eType) == kInvalidBBKey)
            {
                strError = strPath + ": key '" + strName + "' declared twice with different types";
                return nullptr;
            }
        }

        BlackboardData* pRaw = pData.get();
        m_mapBlackboards[strPath] = std::move(pData);
        return pRaw;
    }

    // ---- 트리 --------------------------------------------------------------

    const BehaviorTree* BehaviorTreeManager::LoadTree(const std::string& strPath,
                                                      std::string& strError)
    {
        auto it = m_mapTrees.find(strPath);
        if (it != m_mapTrees.end())
            return it->second.get();

        // 서브트리가 자기를 다시 부르면 여기서 끊는다.
        for (const std::string& str : m_vecLoading)
        {
            if (str == strPath)
            {
                strError = "circular subtree reference: " + strPath;
                return nullptr;
            }
        }

        auto pCfg = BTConfig::ParseFile(ResolvePath(strPath), strError);
        if (!pCfg || !pCfg->IsObject())
        {
            if (strError.empty())
                strError = strPath + ": root must be an object";
            return nullptr;
        }

        m_vecLoading.push_back(strPath);
        BehaviorTree* pTree = BuildTree(strPath, *pCfg, strError);
        m_vecLoading.pop_back();

        return pTree;
    }

    const BehaviorTree* BehaviorTreeManager::ReloadTree(const std::string& strPath,
                                                        std::string& strError)
    {
        auto pCfg = BTConfig::ParseFile(ResolvePath(strPath), strError);
        if (!pCfg || !pCfg->IsObject())
        {
            if (strError.empty())
                strError = strPath + ": root must be an object";
            return nullptr;
        }

        // 옛 트리를 캐시에서 빼두되 살려둔다. BuildTree 가 같은 키에
        // 새 것을 넣으므로, 빼두지 않으면 대입이 옛 트리를 지워버린다.
        std::unique_ptr<BehaviorTree> pOld;
        auto it = m_mapTrees.find(strPath);
        if (it != m_mapTrees.end())
        {
            pOld = std::move(it->second);
            m_mapTrees.erase(it);
        }

        m_vecLoading.push_back(strPath);
        BehaviorTree* pNew = BuildTree(strPath, *pCfg, strError);
        m_vecLoading.pop_back();

        if (!pNew)
        {
            // 아무것도 바뀌지 않은 것으로 만든다. 반쯤 지어진 트리는
            // BuildTree 가 이미 버렸다.
            if (pOld)
                m_mapTrees[strPath] = std::move(pOld);
            return nullptr;
        }

        if (pOld)
        {
            pOld->SetSuccessor(pNew);
            m_vecRetired.push_back(std::move(pOld));
        }

        return pNew;
    }

    BehaviorTree* BehaviorTreeManager::BuildTree(const std::string& strKey, const BTConfig& tCfg,
                                                 std::string& strError)
    {
        auto pTree = std::make_unique<BehaviorTree>();
        pTree->SetName(tCfg.GetString("name", strKey));
        pTree->SetSourcePath(strKey);

        // 블랙보드: 파일을 가리키거나(공유), 인라인 배열이거나(단독 트리).
        const BTConfig* pBB = tCfg.Get("blackboard");
        if (pBB && pBB->GetType() == BTConfig::TYPE::STRING)
        {
            // 문자열이면 파일 경로다. 공유 블랙보드를 통째로 베껴 넣는다 —
            // 트리마다 BlackboardData 를 하나씩 들되 키 번호는 같아야
            // 서브트리와 부모가 같은 값을 본다.
            std::string strPath;
            {
                const BTConfig* p = tCfg.Get("blackboard");
                strPath = p ? tCfg.GetString("blackboard", "") : "";
            }

            BlackboardData* pShared = LoadBlackboard(strPath, strError);
            if (!pShared)
                return nullptr;

            for (size_t i = 0; i < pShared->KeyCount(); ++i)
            {
                const BBKey iKey = static_cast<BBKey>(i);
                pTree->BBData().AddKey(pShared->GetKeyName(iKey), pShared->GetKeyType(iKey));
            }
        }
        else if (pBB && pBB->IsArray())
        {
            for (size_t i = 0; i < pBB->Size(); ++i)
            {
                const BTConfig* pKey = pBB->At(i);
                if (!pKey || !pKey->IsObject())
                {
                    strError = strKey + ": blackboard entry " + std::to_string(i)
                             + " is not an object";
                    return nullptr;
                }

                const std::string strName = pKey->GetString("key", "");
                const BB_TYPE eType = ParseBBType(pKey->GetString("type", ""));
                if (strName.empty() || eType == BB_TYPE::NONE)
                {
                    strError = strKey + ": blackboard entry " + std::to_string(i)
                             + " needs a name and a valid type";
                    return nullptr;
                }

                pTree->BBData().AddKey(strName, eType);
            }
        }

        const BTConfig* pRoot = tCfg.Get("root");
        if (!pRoot || !pRoot->IsObject())
        {
            strError = strKey + ": missing \"root\" object";
            return nullptr;
        }

        BTCompositeNode* pRootNode = BuildComposite(*pTree, *pRoot, strError);
        if (!pRootNode)
            return nullptr;

        pTree->SetRoot(pRootNode);

        // 여기서 ExecutionIndex 와 MemoryOffset 이 정해진다 — 조립이 끝난
        // 뒤 딱 한 번이어야 한다.
        pTree->Initialize();

        BehaviorTree* pRaw = pTree.get();
        m_mapTrees[strKey] = std::move(pTree);
        return pRaw;
    }

    BTCompositeNode* BehaviorTreeManager::BuildComposite(BehaviorTree& tTree, const BTConfig& tCfg,
                                                         std::string& strError)
    {
        const std::string strType = tCfg.GetString("type", "");
        if (strType.empty())
        {
            strError = "node without \"type\"";
            return nullptr;
        }

        BTNode* pNode = BTNodeFactory::Create(strType);
        if (!pNode)
        {
            strError = "unknown node type \"" + strType + "\"";
            return nullptr;
        }

        BTCompositeNode* pComposite = dynamic_cast<BTCompositeNode*>(pNode);
        if (!pComposite)
        {
            delete pNode;
            strError = "\"" + strType + "\" is not a composite (only composites can have children)";
            return nullptr;
        }

        tTree.Own(std::unique_ptr<BTCompositeNode>(pComposite));
        // 에디터가 이 노드를 파일에서 되찾는 유일한 끈이다.
        pComposite->SetSourceSpan(tCfg.SrcBegin(), tCfg.SrcEnd());

        const std::string strName = tCfg.GetString("name", "");
        if (!strName.empty())
            pComposite->SetNodeName(strName);

        if (!pComposite->Configure(tCfg, tTree))
        {
            strError = "\"" + strType + "\" rejected its configuration";
            return nullptr;
        }

        if (!BuildServices(tTree, tCfg, pComposite, nullptr, strError))
            return nullptr;

        const BTConfig* pChildren = tCfg.Get("children");
        if (!pChildren || !pChildren->IsArray() || pChildren->Size() == 0)
        {
            strError = "composite \"" + strType + "\" needs a non-empty \"children\" array";
            return nullptr;
        }

        for (size_t i = 0; i < pChildren->Size(); ++i)
        {
            const BTConfig* pChild = pChildren->At(i);
            if (!pChild || !pChild->IsObject())
            {
                strError = "child " + std::to_string(i) + " of \"" + strType + "\" is not an object";
                return nullptr;
            }

            if (!BuildChild(tTree, *pComposite, *pChild, strError))
                return nullptr;
        }

        return pComposite;
    }

    bool BehaviorTreeManager::BuildChild(BehaviorTree& tTree, BTCompositeNode& tParent,
                                         const BTConfig& tCfg, std::string& strError)
    {
        const std::string strType = tCfg.GetString("type", "");
        if (strType.empty())
        {
            strError = "child without \"type\"";
            return false;
        }

        // 자식이 복합인지 태스크인지는 만들어 봐야 안다. 복합이면
        // BuildComposite 가 다시 만드는 것을 피하려고 여기서 한 번만 만든다.
        BTNode* pProbe = BTNodeFactory::Create(strType);
        if (!pProbe)
        {
            strError = "unknown node type \"" + strType + "\"";
            return false;
        }

        const bool bIsComposite = (dynamic_cast<BTCompositeNode*>(pProbe) != nullptr);
        delete pProbe;

        int iChildIndex = -1;

        if (bIsComposite)
        {
            BTCompositeNode* pChild = BuildComposite(tTree, tCfg, strError);
            if (!pChild)
                return false;

            iChildIndex = tParent.AddChildComposite(pChild);
        }
        else
        {
            BTNode* pNode = BTNodeFactory::Create(strType);
            BTTaskNode* pTask = dynamic_cast<BTTaskNode*>(pNode);
            if (!pTask)
            {
                delete pNode;
                strError = "\"" + strType + "\" is neither a composite nor a task";
                return false;
            }

            tTree.Own(std::unique_ptr<BTTaskNode>(pTask));
            pTask->SetSourceSpan(tCfg.SrcBegin(), tCfg.SrcEnd());

            const std::string strName = tCfg.GetString("name", "");
            if (!strName.empty())
                pTask->SetNodeName(strName);

            if (!pTask->Configure(tCfg, tTree))
            {
                strError = "\"" + strType + "\" rejected its configuration";
                return false;
            }

            if (!BuildServices(tTree, tCfg, nullptr, pTask, strError))
                return false;

            iChildIndex = tParent.AddChildTask(pTask);
        }

        // 데코레이터는 자식을 붙인 뒤에 단다 — 자식 번호가 있어야 한다.
        const BTConfig* pDecorators = tCfg.Get("decorators");
        if (!pDecorators)
            return true;

        if (!pDecorators->IsArray())
        {
            strError = "\"decorators\" must be an array";
            return false;
        }

        for (size_t i = 0; i < pDecorators->Size(); ++i)
        {
            const BTConfig* pDecCfg = pDecorators->At(i);
            if (!pDecCfg || !pDecCfg->IsObject())
            {
                strError = "decorator " + std::to_string(i) + " is not an object";
                return false;
            }

            const std::string strDecType = pDecCfg->GetString("type", "");
            BTNode* pNode = BTNodeFactory::Create(strDecType);
            BTDecorator* pDec = dynamic_cast<BTDecorator*>(pNode);
            if (!pDec)
            {
                delete pNode;
                strError = "\"" + strDecType + "\" is not a decorator";
                return false;
            }

            tTree.Own(std::unique_ptr<BTDecorator>(pDec));
            pDec->SetSourceSpan(pDecCfg->SrcBegin(), pDecCfg->SrcEnd());

            const std::string strName = pDecCfg->GetString("name", "");
            if (!strName.empty())
                pDec->SetNodeName(strName);

            if (!pDec->Configure(*pDecCfg, tTree))
            {
                strError = "decorator \"" + strDecType + "\" rejected its configuration";
                return false;
            }

            tParent.AddDecorator(iChildIndex, pDec);
        }

        return true;
    }

    bool BehaviorTreeManager::BuildServices(BehaviorTree& tTree, const BTConfig& tCfg,
                                            BTCompositeNode* pComposite, BTTaskNode* pTask,
                                            std::string& strError)
    {
        const BTConfig* pServices = tCfg.Get("services");
        if (!pServices)
            return true;

        if (!pServices->IsArray())
        {
            strError = "\"services\" must be an array";
            return false;
        }

        for (size_t i = 0; i < pServices->Size(); ++i)
        {
            const BTConfig* pSvcCfg = pServices->At(i);
            if (!pSvcCfg || !pSvcCfg->IsObject())
            {
                strError = "service " + std::to_string(i) + " is not an object";
                return false;
            }

            const std::string strSvcType = pSvcCfg->GetString("type", "");
            BTNode* pNode = BTNodeFactory::Create(strSvcType);
            BTService* pSvc = dynamic_cast<BTService*>(pNode);
            if (!pSvc)
            {
                delete pNode;
                strError = "\"" + strSvcType + "\" is not a service";
                return false;
            }

            tTree.Own(std::unique_ptr<BTService>(pSvc));
            pSvc->SetSourceSpan(pSvcCfg->SrcBegin(), pSvcCfg->SrcEnd());

            const std::string strName = pSvcCfg->GetString("name", "");
            if (!strName.empty())
                pSvc->SetNodeName(strName);

            if (!pSvc->Configure(*pSvcCfg, tTree))
            {
                strError = "service \"" + strSvcType + "\" rejected its configuration";
                return false;
            }

            if (pComposite)
                pComposite->AddService(pSvc);
            else if (pTask)
                pTask->AddService(pSvc);
        }

        return true;
    }
}
