#pragma once
#include "../Component/Component.h"
namespace Engine
{
    // Phase B.5 — Camera migrated from Drawable to Component. Camera doesn't
    // render itself (PreDraw was empty). It owns a Transform component for
    // its world placement and provides view/projection matrices to other
    // systems. Lifecycle is driven by the owning GameObject.
    class ENGINE_DLL Camera :
        public Component
    {
        friend class Scene;

    public:
        enum class PROJECT_TYPE
        {
            ORTHOGONAL,
            PERSPECTIVE,
            END
        };

    public:
        Camera();
        Camera(const Camera& cam);
    public:
        virtual ~Camera() override = default;

    private:
        std::shared_ptr<class Transform> m_pTransform;
        Matrix matView;
        float   m_fSpeed;
        bool m_bControl;
        Matrix m_matProj;
        Matrix m_matVP;
        PROJECT_TYPE m_eProjType;
        float m_fRatio;
        float m_fAngle;
        float m_fNear;
        // World height the orthographic volume spans. Zero or less means
        // "follow the back-buffer height", which makes one world unit equal
        // one pixel. The width always comes from this height times m_fRatio,
        // so a change in aspect widens the view instead of squashing it.
        float m_fOrthoSize;
        CAMERA_TYPE m_eCameraType;

        // Trauma-based screen shake. AddTrauma accumulates a [0,1] kick;
        // Update decays it and bakes a smooth sine-noise offset into the
        // view matrix only (the Transform is left untouched so the
        // player-follow and Update-phase picking still read a clean
        // position). Offset is along the camera's screen-plane axes.
        float   m_fTrauma     = 0.f;
        float   m_fShakeTime  = 0.f;
        Vector3 m_vShakeOffset = Vector3(0.f, 0.f, 0.f);

    private:
        void UpdateShake(float fDeltaTime);

    public:
        const Matrix& GetView()  const noexcept;
        virtual void Reset() override;
        void UpdateView();
        // Add a screen-shake impulse (clamped to [0,1]). Bosses fire this
        // on death; the shake eases out over the next few frames.
        void AddTrauma(float fAmount);
        const Matrix& GetInvView() const noexcept;
        void SetProjectType(PROJECT_TYPE eType);

        // Vertical world height the orthographic projection spans. Pass
        // zero or less to go back to the default of following the
        // back-buffer height (one world unit per pixel). Rebuilds the
        // projection right away when the camera is already orthographic.
        //
        // The volume is (-halfW, +halfW, +halfH, -halfH), so the origin is
        // the centre of the screen. halfW = halfH * m_fRatio, which means a
        // wider window shows more to the left and right and leaves the
        // vertical field of view alone.
        void SetOrthoSize(float fWorldHeight);
        // The value actually in effect. Returns the current back-buffer
        // height while the size is on automatic (zero).
        float GetOrthoSize() const noexcept;

        // Re-derives the projection from the back-buffer size: the aspect
        // ratio for PERSPECTIVE, and for ORTHOGONAL the aspect plus (when
        // SetOrthoSize was never called) the back-buffer height itself.
        // Both are read once at construction, so a resolution change has to
        // say so. Graphics::Resize calls this for every camera it holds.
        void OnScreenResize();
        float GetAngle() const noexcept;
        float GetRatio() const noexcept;
        float GetNear() const noexcept;
        const Matrix& GetProjectMatrix()    const noexcept;
        const Matrix& GetViewProject()    const noexcept;
        Vector3 CameraPosToWorldPos(const Vector2& vCameraPos)   const;
        Vector3 ScreenPosToClipPos(const Vector2& vScreenPos)    const;
        // World → screen pixels. Returns true if the point is in front of
        // the camera (clip w > 0); outPxX/outPxY are the back-buffer
        // pixel coords, outW is the clip-space w (useful for depth
        // attenuation / size-with-distance). When the function returns
        // false the world point is behind the camera and the outputs
        // are not meaningful.
        bool WorldToScreen(const Vector3& vWorld,
                           float& outPxX, float& outPxY, float& outW) const;
        void SetCameraType(CAMERA_TYPE eType);
        CAMERA_TYPE GetCameraType() const noexcept { return m_eCameraType; }

    public:
        virtual bool Init() override;
        virtual void Input(float fDeltaTime) override;
        virtual void Update(float fDeltaTime) override;
        virtual void Collision(float fDeltaTime) override;
        virtual void PostUpdate(float fDeltaTime) override;
        virtual std::shared_ptr<Component> Clone() override;
        virtual std::shared_ptr<class Transform> GetTransform() const override { return m_pTransform; }

    public:
        virtual void Save(FILE* pFile) override;
        virtual void Load(FILE* pFile) override;

    public:
        void CameraMoveFront(float fDeltaTime);
        void CameraMoveBack(float fDeltaTime);
        void CameraMoveLeft(float fDeltaTime);
        void CameraMoveRight(float fDeltaTime);
        void CameraMoveUp(float fDeltaTime);
        void CameraMoveDown(float fDeltaTime);
    };

}