#pragma once

#include "../../Core/Macro.h"

#include <cstdint>
#include <limits>
#include <string>

// 언리얼 AIModule 의 BehaviorTreeTypes.h 에 해당한다.
//
// 이 폴더 전체가 언리얼 행동트리(UE 5.4 Engine/Source/Runtime/AIModule)의
// semantics 포팅이다. 노드 어휘가 아니라 **실행 모델**을 옮기는 것이 목적이다:
// 활성 노드를 기억하고, 데코레이터가 블랙보드 키를 관찰하다가 우선순위가
// 높은 가지로 실행 중인 태스크를 잘라내고 점프한다.
//
// 언리얼과 다른 점은 셋뿐이다.
//   - UObject 리플렉션이 없으므로 노드 타입은 BTNodeFactory 에 문자열로
//     등록한다 (Core/ObjectFactory.h 의 SceneFactory 와 같은 패턴).
//   - FName -> std::string, TArray -> std::vector, 델리게이트 -> std::function.
//   - GameplayTasks · VisLog · 에디터 연동은 없다.
//
// 노드는 트리 에셋이 한 벌만 들고 유닛마다 공유한다. 유닛별 상태는
// BehaviorTreeInstance 의 메모리 블록에 있고 노드는 MemoryOffset 으로
// 그것을 집는다 (BTNode::GetNodeMemory). 야생 수십 마리가 각자 트리를
// 들지 않는 이유가 이것이다.

namespace Engine
{
    // 태스크의 결과. 언리얼 EBTNodeResult 와 값·뜻이 같다.
    enum class BT_RESULT : uint8_t
    {
        SUCCEEDED,      // 끝났다 — 성공
        FAILED,         // 끝났다 — 실패
        ABORTED,        // 중단되어 끝났다 (실패로 취급한다)
        IN_PROGRESS,    // 아직 안 끝났다. FinishLatentTask 로 나중에 알린다.
    };

    // 데코레이터가 관찰 중 조건이 바뀌었을 때 무엇을 자를 수 있는가.
    // 언리얼 EBTFlowAbortMode 그대로다. 이 프레임워크의 핵심 한 줄이다 —
    // 매 프레임 뿌리부터 다시 돌지 않고도 우선순위가 지켜지는 이유가 이것이다.
    enum class BT_ABORT : uint8_t
    {
        NONE,           // 진입할 때 한 번만 본다. 관찰하지 않는다.
        LOWER_PRIORITY, // 조건이 참이 되면, 실행 중인 더 낮은 우선순위를 자르고 이리 온다.
        SELF,           // 조건이 거짓이 되면, 이 가지에서 실행 중인 것을 자른다.
        BOTH,           // 둘 다.
    };

    // 인스턴스의 활성 노드가 무엇을 하고 있는가.
    enum class BT_ACTIVE : uint8_t
    {
        COMPOSITE,      // 아직 태스크에 못 내려갔다
        ACTIVE_TASK,    // 태스크가 돌고 있다
        ABORTING_TASK,  // 중단을 기다리는 중 (AbortTask 가 IN_PROGRESS 를 냈다)
        INACTIVE_TASK,  // 끝났고 다음 검색을 기다린다
    };

    // 노드 메모리를 처음 잡는 것인지, 인스턴스를 재사용하는 것인지.
    enum class BT_MEM_INIT : uint8_t { INITIALIZE, RESTORE_SUBTREE };
    enum class BT_MEM_CLEAR : uint8_t { DESTROY, STORE_SUBTREE };

    // 트리 안에서 노드 하나를 가리키는 좌표이자 **우선순위**다.
    //
    // ExecutionIndex 는 트리를 DFS 전위 순회한 순서라, 작을수록 왼쪽 =
    // 우선순위가 높다. InstanceIndex 는 서브트리 스택에서의 깊이이고,
    // 뿌리에 가까운 인스턴스가 더 중요하다 (서브트리가 부모의 판단을
    // 뒤집을 수는 없다).
    struct ENGINE_DLL BTNodeIndex
    {
        static constexpr uint16_t INVALID = (std::numeric_limits<uint16_t>::max)();

        uint16_t iInstance      = INVALID;
        uint16_t iExecution     = INVALID;

        BTNodeIndex() = default;
        BTNodeIndex(uint16_t iInstanceIndex, uint16_t iExecutionIndex)
            : iInstance(iInstanceIndex), iExecution(iExecutionIndex) {}

        bool IsSet() const { return iInstance < INVALID; }

        // 언리얼 FBTNodeIndex::TakesPriorityOver 와 같다.
        bool TakesPriorityOver(const BTNodeIndex& tOther) const
        {
            // 뿌리에 가까운 인스턴스가 더 중요하다
            if (iInstance != tOther.iInstance)
                return iInstance < tOther.iInstance;

            // 같은 인스턴스 안에서는 왼쪽이 더 중요하다
            return iExecution < tOther.iExecution;
        }

        bool operator==(const BTNodeIndex& t) const
        {
            return iInstance == t.iInstance && iExecution == t.iExecution;
        }
        bool operator!=(const BTNodeIndex& t) const { return !(*this == t); }

        std::string Describe() const;
    };

    // 노드 인덱스의 닫힌 구간. 데코레이터가 자기 가지 전체를 가리킬 때 쓴다 —
    // 가지의 첫 노드부터 마지막 자손까지가 ExecutionIndex 상 연속이라
    // 이 두 값만으로 "이 노드가 내 가지 안에 있는가" 가 판정된다.
    struct ENGINE_DLL BTNodeIndexRange
    {
        BTNodeIndex tFrom;
        BTNodeIndex tTo;

        BTNodeIndexRange() = default;
        BTNodeIndexRange(const BTNodeIndex& tF, const BTNodeIndex& tT)
            : tFrom(tF), tTo(tT) {}

        bool IsSet() const { return tFrom.IsSet() && tTo.IsSet(); }

        bool Contains(const BTNodeIndex& t) const
        {
            return t.iInstance == tFrom.iInstance
                && tFrom.iExecution <= t.iExecution
                && t.iExecution <= tTo.iExecution;
        }
    };

    // 복합 노드가 자식 번호 대신 돌려주는 특수값.
    namespace BTSpecialChild
    {
        constexpr int NOT_INITIALIZED  = -1;   // 아직 한 번도 안 들어갔다
        constexpr int RETURN_TO_PARENT = -2;   // 이 복합 노드는 끝났다
    }

    ENGINE_DLL const char* DescribeResult(BT_RESULT e);
    ENGINE_DLL const char* DescribeAbortMode(BT_ABORT e);
}
