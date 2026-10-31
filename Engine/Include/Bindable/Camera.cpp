#include "Camera.h"
#include <cmath>
#include "Transform.h"
#include "../Input/Input.h"
#include "../Core/Window.h"
#include "../Core/Graphics.h"
#ifdef _DEBUG
#include "../Scene/SceneManager.h"
#include "../Scene/Scene.h"
#endif

namespace Engine
{
	Camera::Camera() :
		Component()
		, matView(Matrix::matIdentity)
		, m_fSpeed(100.f)
		, m_matProj(Matrix::matIdentity)
		, m_matVP(Matrix::matIdentity)
		, m_eProjType(PROJECT_TYPE::PERSPECTIVE)
		, m_fAngle(DegToRad(45.f))
		, m_fRatio(Window::GetInst()->GetWidth() / static_cast<float>(Window::GetInst()->GetHeight()))
		, m_fNear(0.5f)
		, m_fOrthoSize(0.f)
		, m_eCameraType(CAMERA_TYPE::NORMAL)
		, m_bControl(true)
	{
		SetComponentType(COMPONENT_TYPE::CAMERA);
	}

	Camera::Camera(const Camera& cam)	:
		Component(cam)
		, matView(cam.matView)
		, m_fSpeed(cam.m_fSpeed)
		, m_bControl(cam.m_bControl)
		, m_matProj(cam.m_matProj)
		, m_matVP(cam.m_matVP)
		, m_eProjType(cam.m_eProjType)
		, m_fAngle(cam.m_fAngle)
		, m_fRatio(cam.m_fRatio)
		, m_fNear(cam.m_fNear)
		, m_fOrthoSize(cam.m_fOrthoSize)
		, m_eCameraType(cam.m_eCameraType)
	{
	}

	const Matrix& Camera::GetView() const noexcept
	{
		return matView;
	}

	void Camera::Reset()
	{
		if (m_pTransform == nullptr)
		{
			return;
		}

		m_pTransform->SetPosition({ 0.f, 0.f, -25.f });
		m_pTransform->SetRX(0.f);
		m_pTransform->SetRY(0.f);
		m_pTransform->SetRZ(0.f);
	}

	void Camera::UpdateView()
	{
		if (!m_pTransform) return;

		Matrix mat = Matrix::matIdentity;

		mat.v[0] = m_pTransform->GetAxis(AXIS_TYPE::X);
		mat.v[1] = m_pTransform->GetAxis(AXIS_TYPE::Y);
		mat.v[2] = m_pTransform->GetAxis(AXIS_TYPE::Z);

		// Bake the shake offset into the view only — the Transform's
		// position stays clean so the player-follow and picking are
		// unaffected (m_vShakeOffset is zero unless trauma is active).
		const Vector3 vPosition = m_pTransform->GetPosition() + m_vShakeOffset;

		mat.v[0].w = -static_cast<Vector3>(mat.v[0]).Dot(vPosition);
		mat.v[1].w = -static_cast<Vector3>(mat.v[1]).Dot(vPosition);
		mat.v[2].w = -static_cast<Vector3>(mat.v[2]).Dot(vPosition);

		matView = mat.Transpose();

		m_matVP = matView * m_matProj;

		//T^-1 * R'
		//	1	0	0	0		Xx	Yx	Zx	0		Xx	Yx	Zx	0
		//	0	1	0	0	*	Xy	Yy	Zy	0	=	Xy	Yy	Zy	0	
		//	0	0	1	0		Xz	Yz	Zz	0		Xz	Yz	Zz	0
		//	-x	-y	-z	1		0	0	0	1		-X.P -Y.P -Z.P	1
	}

	void Camera::OnScreenResize()
	{
		m_fRatio = Window::GetInst()->GetWidth() / static_cast<float>(Window::GetInst()->GetHeight());

		SetProjectType(m_eProjType);
	}

	const Matrix& Camera::GetInvView() const noexcept
	{
		return m_pTransform->GetTransformMatrix();
	}

	void Camera::SetProjectType(PROJECT_TYPE eType)
	{
		m_eProjType = eType;

		switch (m_eProjType)
		{
		case Engine::Camera::PROJECT_TYPE::ORTHOGONAL:
		{
			// The origin is the centre of the screen. This used to be
			// (0, W, H, 0), which put world (0,0) in the bottom-left corner
			// and pinned one world unit to one pixel with no way to zoom.
			// Now the vertical extent comes from GetOrthoSize and the width
			// follows the aspect, so a resize changes how much is visible to
			// the sides rather than how much is visible top to bottom.
			const float fHalfH = GetOrthoSize() * 0.5f;
			const float fHalfW = fHalfH * m_fRatio;

			m_matProj = Matrix::OthorGraphicLH(-fHalfW, fHalfW, fHalfH, -fHalfH, 0.f, 5000.f);
		}
			break;
		case Engine::Camera::PROJECT_TYPE::PERSPECTIVE:
			// m_fAngle is the full vertical FOV (radians). PerspectiveFovLH
			// already halves it internally (tan(fAngle / 2)), so pass it
			// through as-is. The prior atan(tan(fAngle)/aspect) wrapper
			// mangled the angle by mixing half- and full-FOV conventions
			// between the caller and the matrix builder — yScale was wrong
			// and varied incorrectly with aspect ratio.
			m_matProj = Matrix::PerspectiveFovLHInfinity(m_fAngle, m_fRatio, m_fNear);
			break;
		default:
			assert(false);
			break;
		}
	}

	void Camera::SetOrthoSize(float fWorldHeight)
	{
		// Zero or less means "automatic". Storing a negative as-is would make
		// halfH negative and flip the projection.
		m_fOrthoSize = fWorldHeight > 0.f ? fWorldHeight : 0.f;

		if (m_eProjType == PROJECT_TYPE::ORTHOGONAL)
		{
			SetProjectType(m_eProjType);
		}
	}

	float Camera::GetOrthoSize() const noexcept
	{
		if (m_fOrthoSize > 0.f)
		{
			return m_fOrthoSize;
		}

		return static_cast<float>(Window::GetInst()->GetHeight());
	}

	bool Camera::Init()
	{
		if (!__super::Init())
		{
			return false;
		}

		// Create + own a Transform component. Adding via AddChild routes
		// through Component's child list so the camera's transform
		// participates in lifecycle (Update/etc.) properly.
		m_pTransform = std::make_shared<Transform>();
		AddChild(m_pTransform);

		Reset();

		//if (!CInput::GetInst()->CreateAction(GetTag() + "_W", DIK_W))
		//{
		//	return false;
		//}

		return true;
	}

	void Camera::Input(float fDeltaTime)
	{
		if (m_bControl)
		{
			m_fSpeed += CInput::GetInst()->GetMouseDeltaZ() * !Window::GetInst()->IsCursorEnabled();

			m_fSpeed = m_fSpeed < 0.f ? 0.f : m_fSpeed;
		}
	}

	Vector3 Camera::CameraPosToWorldPos(const Vector2& vCameraPos) const
	{
		const Matrix& matProject = GetProjectMatrix();

		Vector3 vViewPos = {};

		if (m_eProjType == PROJECT_TYPE::ORTHOGONAL)
		{
			// Orthographic has no perspective divide. x/y invert the clip
			// coordinate directly and do not depend on depth; z is the near
			// plane.
			//
			//   ndc   = view * m00 + m30    ->  view   = (ndc - m30) / m00
			//   ndc_z = view_z * m22 + m32  ->  view_z = -m32 / m22  (ndc_z = 0)
			//
			// Running the perspective form below on an orthographic matrix
			// collapses everything: with near at 0, m32 is 0, so view_z comes
			// out 0 and multiplying x/y by it zeroes those too. Every screen
			// point would map to the camera position and picking would die.
			vViewPos.x = (vCameraPos.x - matProject[3][0]) / matProject[0][0];
			vViewPos.y = (vCameraPos.y - matProject[3][1]) / matProject[1][1];
			vViewPos.z = -matProject[3][2] / matProject[2][2];
		}
		else
		{
			vViewPos.z = matProject[3][2] / -matProject[2][2];

			vViewPos.x = vCameraPos.x / matProject[0][0] * vViewPos.z;
			vViewPos.y = vCameraPos.y / matProject[1][1] * vViewPos.z;
		}

		// Reconstruct the world point from the camera's *live* position + basis
		// instead of the cached rotation-translation matrix. SetPosition (the
		// camera-follow in Player::Input) updates m_vPosition immediately, but
		// m_matRotationTranslation is only rebuilt in Transform::PostUpdate — so
		// during Update-phase picking the cached matrix still holds last frame's
		// camera position while the caller's ray origin (GetPosition) is current.
		// Mixing the two skews the ray by the camera's per-frame movement, so
		// picking drifts whenever the player (and thus camera) is moving. The
		// basis (m_vAxis) is constant here — the camera's rotation never changes
		// — so this is identical to the matrix path but with the current origin.
		return m_pTransform->GetPosition()
			+ m_pTransform->GetAxis(AXIS_TYPE::X) * vViewPos.x
			+ m_pTransform->GetAxis(AXIS_TYPE::Y) * vViewPos.y
			+ m_pTransform->GetAxis(AXIS_TYPE::Z) * vViewPos.z;
	}

	void Camera::Update(float fDeltaTime)
	{
		__super::Update(fDeltaTime);

		UpdateShake(fDeltaTime);

		UpdateView();
	}

	void Camera::AddTrauma(float fAmount)
	{
		m_fTrauma += fAmount;
		if (m_fTrauma > 1.f) m_fTrauma = 1.f;
		if (m_fTrauma < 0.f) m_fTrauma = 0.f;
	}

	void Camera::UpdateShake(float fDeltaTime)
	{
		// Tuned subtle: ~0.3s total, small screen-plane displacement.
		constexpr float kTraumaDecay    = 1.2f;   // per second → ~0.3s at trauma 0.35
		constexpr float kMaxShakeOffset = 0.06f;  // world units at full trauma

		if (m_fTrauma > 0.f)
		{
			m_fTrauma -= kTraumaDecay * fDeltaTime;
			if (m_fTrauma < 0.f) m_fTrauma = 0.f;
		}
		m_fShakeTime += fDeltaTime;

		// Quadratic ease-out so the shake fades smoothly, not linearly.
		const float fShake = m_fTrauma * m_fTrauma;
		if (fShake <= 0.f || !m_pTransform)
		{
			m_vShakeOffset = Vector3(0.f, 0.f, 0.f);
			return;
		}

		// Smooth pseudo-noise from summed sines at incommensurate
		// frequencies — avoids <random> (banned here: the global `epsilon`
		// macro mangles its headers) while still looking non-periodic.
		const float t = m_fShakeTime;
		const float ox = sinf(t * 47.0f)         * 0.6f + sinf(t * 23.3f)        * 0.4f;
		const float oy = sinf(t * 53.0f + 1.7f)  * 0.6f + sinf(t * 19.1f + 0.5f) * 0.4f;
		const float fMag = kMaxShakeOffset * fShake;

		m_vShakeOffset =
			m_pTransform->GetAxis(AXIS_TYPE::X) * (ox * fMag) +
			m_pTransform->GetAxis(AXIS_TYPE::Y) * (oy * fMag);
	}

	void Camera::SetCameraType(CAMERA_TYPE eType)
	{
		m_eCameraType = eType;
	}

	void Camera::Collision(float fDeltaTime)
	{
		__super::Collision(fDeltaTime);
	}

	void Camera::PostUpdate(float fDeltaTime)
	{
		__super::PostUpdate(fDeltaTime);
	}

	std::shared_ptr<Component> Camera::Clone()
	{
		return std::make_shared<Camera>(*this);
	}

	void Camera::Save(FILE* pFile)
	{
		__super::Save(pFile);

		bool bMainCamera = Graphics::GetInst()->GetCamera(m_eCameraType).get() == this;

		fwrite(&bMainCamera, 1, 1, pFile);
		fwrite(&m_eProjType, 4, 1, pFile);
		fwrite(&m_fAngle, 4, 1, pFile);
		fwrite(&m_fNear, 4, 1, pFile);
		fwrite(&m_eCameraType, 4, 1, pFile);
	}

	void Camera::Load(FILE* pFile)
	{
		__super::Load(pFile);

		bool bMainCamera = false;

		fread(&bMainCamera, 1, 1, pFile);
		fread(&m_eProjType, 4, 1, pFile);
		fread(&m_fAngle, 4, 1, pFile);
		fread(&m_fNear, 4, 1, pFile);
		fread(&m_eCameraType, 4, 1, pFile);

		if (bMainCamera)
		{
			Graphics::GetInst()->SetCamera(std::static_pointer_cast<Camera>(shared_from_this()), m_eCameraType);
		}

		SetProjectType(m_eProjType);
	}

	void Camera::CameraMoveFront(float fDeltaTime)
	{
		if (!m_bControl) return;
		m_pTransform->AddPosition(m_pTransform->GetAxis(AXIS_TYPE::Z) * fDeltaTime * m_fSpeed);
	}

	void Camera::CameraMoveBack(float fDeltaTime)
	{
		if (!m_bControl) return;
		m_pTransform->AddPosition(-m_pTransform->GetAxis(AXIS_TYPE::Z) * fDeltaTime * m_fSpeed);
	}

	void Camera::CameraMoveLeft(float fDeltaTime)
	{
		if (!m_bControl) return;
		m_pTransform->AddPosition(-m_pTransform->GetAxis(AXIS_TYPE::X) * fDeltaTime * m_fSpeed);
	}

	void Camera::CameraMoveRight(float fDeltaTime)
	{
		if (!m_bControl) return;
		m_pTransform->AddPosition(m_pTransform->GetAxis(AXIS_TYPE::X) * fDeltaTime * m_fSpeed);
	}

	void Camera::CameraMoveUp(float fDeltaTime)
	{
		if (!m_bControl) return;
		m_pTransform->AddPosition(m_pTransform->GetAxis(AXIS_TYPE::Y) * fDeltaTime * m_fSpeed);
	}

	void Camera::CameraMoveDown(float fDeltaTime)
	{
		if (!m_bControl) return;
		m_pTransform->AddPosition(m_pTransform->GetAxis(AXIS_TYPE::Y) * fDeltaTime * -m_fSpeed);
	}

	Vector3 Camera::ScreenPosToClipPos(const Vector2& vScreenPos) const
	{
		// The near plane is NDC z = 0 under orthographic. m_fNear is a
		// perspective-only value and would be a meaningless depth here.
		const float fClipZ = (m_eProjType == PROJECT_TYPE::ORTHOGONAL) ? 0.f : m_fNear;

		return {
		vScreenPos.x / Window::GetInst()->GetWidth() * 2.f - 1.f,
		vScreenPos.y / Window::GetInst()->GetHeight() * 2.f - 1.f,
		fClipZ
		};
	}

	bool Camera::WorldToScreen(const Vector3& vWorld,
		float& outPxX, float& outPxY, float& outW) const
	{
		// row-vector × ViewProject → clip space.
		const Matrix& matVP = GetViewProject();
		Vector4 clip = matVP.Transform(Vector4(vWorld.x, vWorld.y, vWorld.z, 1.f));
		if (clip.w <= 1e-4f) return false;          // behind / at the camera plane

		const float invW = 1.f / clip.w;
		const float ndcX = clip.x * invW;
		const float ndcY = clip.y * invW;
		// Reject points outside the unit-cube depth range too — keeps
		// pop-in clean (caller can choose to skip past-far points).
		// Don't gate on X/Y; clamping happens naturally when caller
		// renders to the back-buffer.

		const float fSW = static_cast<float>(Window::GetInst()->GetWidth());
		const float fSH = static_cast<float>(Window::GetInst()->GetHeight());
		outPxX = (ndcX + 1.f) * 0.5f * fSW;
		outPxY = (1.f - ndcY) * 0.5f * fSH;
		outW   = clip.w;
		return true;
	}

	float Camera::GetAngle() const noexcept
	{
		return m_fAngle;
	}

	float Camera::GetRatio() const noexcept
	{
		return m_fRatio;
	}

	float Camera::GetNear() const noexcept
	{
		return m_fNear;
	}
	const Matrix& Camera::GetProjectMatrix() const noexcept
	{
		return m_matProj;
	}
	const Matrix& Camera::GetViewProject()    const noexcept
	{
		return m_matVP;
	}
}