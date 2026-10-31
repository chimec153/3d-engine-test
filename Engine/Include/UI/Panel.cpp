#include "Panel.h"

#include "../Bindable/BindableManager.h"
#include "../Bindable/PixelShader.h"
#include "../Bindable/UIRenderer.h"

namespace Engine
{
    Panel::Panel()
        : UIControl()
    {
        Component::SetComponentType(COMPONENT_TYPE::NONE);
    }

    bool Panel::Init()
    {
        if (!UIControl::Init()) return false;

        m_pRenderer = AddUIRenderer("renderer", nullptr);
        if (!m_pRenderer) return false;

        // AddUIRenderer wires the textured "UIPS"; swap in the solid one.
        auto pPS = StaticFindBindable<PixelShader>("UIPSSolid");
        if (!pPS) return false;
        m_pRenderer->SetPixelShader(pPS);
        m_pRenderer->SetTint(m_uColor);
        return true;
    }

    void Panel::SetColor(unsigned int uRGBA)
    {
        m_uColor = uRGBA;
        if (m_pRenderer) m_pRenderer->SetTint(uRGBA);
    }

    std::shared_ptr<Component> Panel::Clone()
    {
        return std::make_shared<Panel>(*this);
    }
}
