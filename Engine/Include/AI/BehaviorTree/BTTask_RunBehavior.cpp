#include "BTTask_RunBehavior.h"
#include "BTConfig.h"
#include "BehaviorTreeManager.h"
#include "BehaviorTreeComponent.h"

namespace Engine
{
    bool BTTask_RunBehavior::Configure(const BTConfig& tCfg, BehaviorTree& tTree)
    {
        const std::string strPath = tCfg.GetString("tree", "");
        if (strPath.empty())
            return false;

        std::string strError;
        m_pSubtree = BehaviorTreeManager::Get().LoadTree(strPath, strError);
        if (!m_pSubtree)
            return false;

        // 서브트리의 키를 부모 트리의 블랙보드에 합친다. 같은 이름 같은
        // 타입이면 같은 번호가 되므로(BlackboardData::AddKey), 부모와
        // 서브트리가 같은 값을 본다 — 둘 다 같은 블랙보드 파일을 가리키면
        // 이 합치기는 아무것도 바꾸지 않는다.
        //
        // 이름은 같은데 타입이 다르면 AddKey 가 kInvalidBBKey 를 내고,
        // 그때는 트리를 거부하는 것이 맞다: 조용히 두면 서브트리가 부모의
        // 엉뚱한 칸을 읽는다.
        const BlackboardData& tSub = m_pSubtree->BBData();
        for (size_t i = 0; i < tSub.KeyCount(); ++i)
        {
            const BBKey iKey = static_cast<BBKey>(i);
            if (tTree.BBData().AddKey(tSub.GetKeyName(iKey), tSub.GetKeyType(iKey)) == kInvalidBBKey)
                return false;
        }

        if (m_strNodeName == "RunBehavior")
            m_strNodeName = "RunBehavior " + m_pSubtree->GetName();

        return true;
    }

    void BTTask_RunBehavior::DescribeProperties(std::vector<BTNodeProperty>& vecOut) const
    {
        BTNode::DescribeProperties(vecOut);
        // 트리 루트 디렉터리에 상대적인 경로다 (BehaviorTreeManager::SetRootDir).
        vecOut.push_back(BTNodeProperty::Text("tree", "", true));
    }

    BT_RESULT BTTask_RunBehavior::ExecuteTask(BehaviorTreeComponent& tOwner, uint8_t*) const
    {
        if (!m_pSubtree)
            return BT_RESULT::FAILED;

        // 인스턴스를 밀어 넣으면 컴포넌트가 그 뿌리부터 검색하도록 요청을
        // 걸어둔다. 여기서는 IN_PROGRESS 로 물러나고, 서브트리가 다 돌면
        // 검색이 스택을 되감으면서 이 태스크를 지나 부모의 다음 자식으로 간다.
        if (!tOwner.PushInstance(m_pSubtree))
            return BT_RESULT::FAILED;

        return BT_RESULT::IN_PROGRESS;
    }
}
