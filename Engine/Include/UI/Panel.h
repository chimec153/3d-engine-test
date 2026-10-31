#pragma once

#include "UIControl.h"

namespace Engine
{
    class UIRenderer;

    // Solid-colour rectangle. No texture — PS_UISolid paints the tint
    // straight out, so a panel costs one quad and one colour.
    //
    // This exists because the project ships exactly two textures
    // (dirt.bmp, noise_01.png). Without it there is no way to draw a
    // background, a node box, or a divider.
    class ENGINE_DLL Panel : public UIControl
    {
    public:
        Panel();
        virtual ~Panel() override = default;

        // 0xRRGGBBAA.
        void SetColor(unsigned int uRGBA);

        virtual bool Init() override;
        virtual std::shared_ptr<Component> Clone() override;

    protected:
        std::shared_ptr<UIRenderer> m_pRenderer;
        unsigned int m_uColor = 0xFFFFFFFF;
    };
}
