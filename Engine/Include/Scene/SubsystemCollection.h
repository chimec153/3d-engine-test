#pragma once

#include <memory>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>

namespace Engine
{
	// 씬마다 게임이 붙이는 객체들 - 언리얼 FSubsystemCollection(UWorld::GetSubsystem)의 자리. 형이 열쇠이고 형마다 하나다.
	// 엔진에 리플렉션이 없어 언리얼처럼 씬이 설 때 다 만들지 않고 처음 GetOrAddSubsystem 할 때 만든다(T 는 기본 생성).
	// 씬과 같이 사라진다 - GetOrAddSubsystem 이 준 shared_ptr 을 든 쪽이 있으면 그쪽이 놓을 때까지 산다.
	//
	// 해시 표가 아니라 목록을 훑는다 - MSVC 의 type_index 해시는 부를 때마다 형 이름 문자열을 다시 해시하고(캐릭터 찾기는 틱마다
	// 수만 번이다), 같은 모듈의 typeid 는 주소 비교로 끝난다. 서브시스템은 몇 개뿐이다.
	class SubsystemCollection
	{
	public:
		// 없으면 nullptr.
		template <typename T>
		T* GetSubsystem() const
		{
			for (const auto& tEntry : m_vecSubsystems)
			{
				if (tEntry.first == std::type_index(typeid(T)))
					return static_cast<T*>(tEntry.second.get());
			}
			return nullptr;
		}

		template <typename T>
		std::shared_ptr<T> GetOrAddSubsystem()
		{
			for (const auto& tEntry : m_vecSubsystems)
			{
				if (tEntry.first == std::type_index(typeid(T)))
					return std::static_pointer_cast<T>(tEntry.second);
			}
			std::shared_ptr<T> pNew = std::make_shared<T>();
			m_vecSubsystems.emplace_back(std::type_index(typeid(T)), pNew);
			return pNew;
		}

	private:
		std::vector<std::pair<std::type_index, std::shared_ptr<void>>> m_vecSubsystems;
	};
}
