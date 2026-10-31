#include "Transform.h"
#include "../Core/Graphics.h"
#include <cstring>
#include "../Core/Window.h"
#include "BindableManager.h"
#include "ConstantBuffer.h"
#include "PointLight.h"
#include "../Shader/StructuredBuffer.h"
#include "Camera.h"
#include "../Render/RenderManager.h"
#include "Transform.h"

namespace Engine
{
	Transform::Transform() :
		Component()
		, m_pConstantBuffer(StaticFindBindable<ConstantBuffer<_tagTransformBuffer>>("Transform"))
		, m_pParentTrasnform(nullptr)
		, m_vPosition(0.f, 0.f, 0.f)
		, m_vVelocity(0.f, 0.f, 0.f)
		, m_vRotation(0.f, 0.f, 0.f)
		, m_vRotationVelocity(0.f, 0.f, 0.f)
		, m_vScale(1.f, 1.f, 1.f)
		, m_vScaleVelocity()
		, m_vRelativePosition()
		, m_vRelativeRotation()
		, m_vRelativeScale(1.f, 1.f, 1.f)
		, m_matTransform()
		, m_matParent(Matrix::matIdentity)
		, m_vAxis()
		, m_bUpdateRotation(true)
		, m_bUpdatePosition(true)
		, m_bUpdateScale(true)
		, m_bInheritParentRotation(true)
		, m_bUpdateWorld(true)
		, m_bCameraVPValid(false)
		, m_bLightVPValid(false)
		, m_eCameraType(CAMERA_TYPE::NORMAL)
	{
		m_tBuffer.matJoint = Matrix::matIdentity;
		SetComponentType(COMPONENT_TYPE::TRANSFORM);
	}

	Transform::Transform(const Transform& buffer) :
		Component(buffer)
		, m_pConstantBuffer(buffer.m_pConstantBuffer)
		, m_pParentTrasnform(nullptr)
		, m_vPosition(buffer.m_vPosition)
		, m_vVelocity(buffer.m_vVelocity)
		, m_vRotation(buffer.m_vRotation)
		, m_vRotationVelocity(buffer.m_vRotationVelocity)
		, m_vScale(buffer.m_vScale)
		, m_vScaleVelocity(buffer.m_vScaleVelocity)
		, m_vRelativePosition(buffer.m_vRelativePosition)
		, m_vRelativeRotation(buffer.m_vRelativeRotation)
		, m_vRelativeScale(buffer.m_vRelativeScale)
		, m_matTransform(buffer.m_matTransform)
		, m_matParent(buffer.m_matParent)
		, m_vAxis()
		, m_bUpdateRotation(true)
		, m_bUpdatePosition(true)
		, m_bUpdateScale(true)
		, m_bInheritParentRotation(buffer.m_bInheritParentRotation)
		, m_bUpdateWorld(true)
		, m_bCameraVPValid(false)
		, m_bLightVPValid(false)
		, m_eCameraType(buffer.m_eCameraType)
	{
		m_tBuffer.matJoint = Matrix::matIdentity;
	}

	void Transform::SetParentTransform(Transform* pParent)
	{
		assert(this != pParent);
		m_pParentTrasnform = pParent;
	}

	void Transform::AddChildTransform(Transform* pChild)
	{
		assert(this != pChild);
		m_ChildTransformList.push_back(pChild);
	}

	void Transform::SetInheritParentRotation(bool bInherit)
	{
		if (m_bInheritParentRotation == bInherit)
			return;

		m_bInheritParentRotation = bInherit;

		// Preserve the current world orientation: recompute the relative
		// rotation under the new inheritance rule (this also re-propagates
		// to children via UpdateRotation).
		UpdateRelativeRotation();
	}

	bool Transform::IsInheritParentRotation() const
	{
		return m_bInheritParentRotation;
	}

	const std::shared_ptr<class ConstantBuffer<_tagTransformBuffer>>& Transform::GetConstantBuffer() const
	{
		return m_pConstantBuffer;
	}

	const _tagTransformBuffer& Transform::GetBuffer() const
	{
		return m_tBuffer;
	}

	void Transform::SetCameraType(CAMERA_TYPE eType)
	{
		m_eCameraType = eType;
	}

	CAMERA_TYPE Transform::GetCameraType() const
	{
		return m_eCameraType;
	}

	void Transform::Update(float fDeltaTime)
	{
	}

	void Transform::PostUpdate(float fDeltaTime)
	{
		// Whether anything this transform owns changed since the last
		// frame. Captured before the blocks below clear the flags.
		const bool bWorldDirty = m_bUpdateRotation || m_bUpdatePosition || m_bUpdateWorld;

		if (m_bUpdateRotation)
		{
			m_bUpdateRotation = false;
			m_bUpdatePosition = false;

			m_matRotation = Matrix::RotationXYZ(m_vRotation);

			m_vAxis[static_cast<int>(AXIS_TYPE::X)] = Vector3::Axis[static_cast<int>(AXIS_TYPE::X)] * m_matRotation;

			m_vAxis[static_cast<int>(AXIS_TYPE::Y)] = Vector3::Axis[static_cast<int>(AXIS_TYPE::Y)] * m_matRotation;

			m_vAxis[static_cast<int>(AXIS_TYPE::Z)] = Vector3::Axis[static_cast<int>(AXIS_TYPE::Z)] * m_matRotation;

			m_matRotationTranslation = m_matRotation * Matrix::TranslateFromVector(m_vPosition);
		}
		else if (m_bUpdatePosition)
		{
			m_bUpdatePosition = false;

			m_matRotationTranslation = m_matRotation * Matrix::TranslateFromVector(m_vPosition);
		}

		if (bWorldDirty)
		{
			m_bUpdateWorld = false;
			// 월드가 바뀌었으니 카메라 상대 행렬도 다시 채워야 한다.
			// 실제 계산은 그릴 때 한다 (EnsureCameraMatrices).
			m_bCameraMatDirty = true;

			RenderManager::GetInst()->NoteTransformRebuild();

			m_matTransform = Matrix::Scaling(m_vScale) * m_matRotationTranslation * m_tBuffer.matJoint;

			m_tBuffer.matWorld = m_matTransform;

			m_tBuffer.matWorld.Transpose();
		}

		// 카메라 상대 행렬은 여기서 채우지 않는다 — 그리는 쪽이 부른다
		// (EnsureCameraMatrices).
		//
		// UI 만 여기 남는다. UI 카메라는 없으므로(GetCamera 가 비어 있다)
		// 그릴 때 채울 것이 없고, 아래가 창 크기에서 직접 클립 행렬을 만든다.
		if (m_eCameraType == CAMERA_TYPE::UI
			&& !Graphics::GetInst()->GetCamera(m_eCameraType))
		{
			// UI-flagged Transform: callers (UIControl / Button / Text)
			// supply pixel-space coordinates — Transform position is the
			// rect's *top-left* pixel and Transform scale is its pixel
			// size. We build the NDC matrix the UI VS expects so a
			// quad at pixel (X, Y) with size (W, H) lands on the
			// matching back-buffer pixels regardless of resolution.
			//
			//   UIQuad maps [0..1] x [0..1] with (0,1) = top-left.
			//   Final NDC:
			//     NDC_X = (pxX + u*pxW) / SW * 2 - 1
			//     NDC_Y = 1 - (pxY + (1-v)*pxH) / SH * 2
			//   → Translate = (pxX/SW*2 - 1, 1 - (pxY+pxH)/SH*2)
			//     Scale     = (pxW/SW*2,    pxH/SH*2)
			const float fSW = static_cast<float>(Window::GetInst()->GetWidth());
			const float fSH = static_cast<float>(Window::GetInst()->GetHeight());
			if (fSW > 0.f && fSH > 0.f)
			{
				const float pxX = m_vPosition.x;
				const float pxY = m_vPosition.y;
				const float pxW = m_vScale.x;
				const float pxH = m_vScale.y;
				// Z rotation, about the rect's own centre, in *pixel*
				// space — rotating in NDC would shear the quad by the
				// aspect ratio. Needed by UI/Line, which is a thin quad
				// turned to the angle between its two endpoints; every
				// other UI widget leaves m_vRotation.z at 0 and this
				// reduces exactly to the old Scale x Translate.
				const float fRot = m_vRotation.z;
				const float fC   = cosf(fRot);
				const float fS   = sinf(fRot);

				const float cx = pxX + pxW * 0.5f;
				const float cy = pxY + pxH * 0.5f;

				// UIQuad feeds (x, y) = (u, v) with (0,1) = top-left, so
				// the local offset from the centre is
				//     ( (x-0.5)*pxW , (0.5-y)*pxH )   [y grows downward]
				// Rotate that, add the centre, then map pixels to NDC.
				const float A = pxW * fC / fSW * 2.f;
				const float B = pxH * fS / fSW * 2.f;
				const float C = (cx - 0.5f * pxW * fC - 0.5f * pxH * fS) / fSW * 2.f - 1.f;

				const float D = -pxW * fS / fSH * 2.f;
				const float E =  pxH * fC / fSH * 2.f;
				const float F = 1.f - (cy - 0.5f * pxW * fS + 0.5f * pxH * fC) / fSH * 2.f;

				// Row-vector convention, same as the Scaling * Translate
				// it replaces: out.x = x*_11 + y*_21 + _41.
				Matrix matClip;
				matClip.ff[0][0] = A;  matClip.ff[0][1] = D;
				matClip.ff[1][0] = B;  matClip.ff[1][1] = E;
				matClip.ff[2][2] = 1.f;
				matClip.ff[3][0] = C;  matClip.ff[3][1] = F;  matClip.ff[3][3] = 1.f;

				matClip.Transpose();
				m_tBuffer.matWorldViewProject = matClip;
			}
			else
			{
				// Window not sized yet (very early frames) — fall back
				// to the old NDC-direct behaviour so the cbuffer isn't
				// left uninitialised.
				m_tBuffer.matWorldViewProject = m_tBuffer.matWorld;
			}
		}

		const std::shared_ptr<LightComponent>& pLight = Graphics::GetInst()->GetLight();

		if (pLight)
		{
			const Matrix& matLightVP = pLight->GetViewProject();

			if (bWorldDirty || !m_bLightVPValid
				|| ::memcmp(&matLightVP, &m_matLastLightVP, sizeof(Matrix)) != 0)
			{
				m_matLastLightVP = matLightVP;
				m_bLightVPValid  = true;

				m_tBuffer.matLightWVP = m_matTransform * matLightVP;

				m_tBuffer.matLightWVP.Transpose();
			}
		}
	}

	void Transform::EnsureCameraMatrices()
	{
		const std::shared_ptr<Camera>& pCamera =
			Graphics::GetInst()->GetCamera(m_eCameraType);

		if (!pCamera)
		{
			return;
		}

		// 오브젝트도 카메라도 그대로면 지난 값이 여전히 맞다.
		const Matrix& matCameraVP = pCamera->GetViewProject();

		if (!m_bCameraMatDirty && m_bCameraVPValid
			&& ::memcmp(&matCameraVP, &m_matLastCameraVP, sizeof(Matrix)) == 0)
		{
			return;
		}

		m_matLastCameraVP = matCameraVP;
		m_bCameraVPValid  = true;
		m_bCameraMatDirty = false;

		RenderManager::GetInst()->NoteCameraMatrixFill();

		UpdateCameraRelateMatrix(pCamera);
	}

	void Transform::Bind()
	{
		// 상수버퍼로 올리기 전에 채운다. 데칼 · 파티클 · UI · 디버그 선까지
		// 버퍼를 읽는 모든 경로가 이 함수를 지나므로, 여기 한 줄이면 오래된
		// 행렬이 새어 나갈 자리가 없다.
		EnsureCameraMatrices();

		if (m_pJointSequenceBuffer)
		{
			m_pJointSequenceBuffer->SetSRV(32);
		}

		m_pConstantBuffer->UpdateBuffer(m_tBuffer);

		m_pConstantBuffer->Bind();
	}

	std::shared_ptr<Component> Transform::Clone()
	{
		return std::make_shared<Transform>(*this);
	}

	void Transform::PostBind()
	{
		// Component has no PostBind to delegate to — Transform's PostBind
		// is now a leaf operation called directly by Drawable.
		if (m_pJointSequenceBuffer)
		{
			m_pJointSequenceBuffer->ResetSRV(32);
		}
	}

	void Transform::Save(FILE* pFile)
	{
		__super::Save(pFile);

		fwrite(&m_vPosition, 12, 1, pFile);
		fwrite(&m_vVelocity, 12, 1, pFile);
		fwrite(&m_vRotation, 12, 1, pFile);
		fwrite(&m_vRotationVelocity, 12, 1, pFile);
		fwrite(&m_vScale, 12, 1, pFile);
		fwrite(&m_vScaleVelocity, 12, 1, pFile);
		fwrite(&m_vRelativePosition, 12, 1, pFile);
		fwrite(&m_vRelativeRotation, 12, 1, pFile);
		fwrite(&m_vRelativeScale, 12, 1, pFile);
		fwrite(&m_eCameraType, 4, 1, pFile);
	}

	void Transform::Load(FILE* pFile)
	{
		__super::Load(pFile);

		fread(&m_vPosition, 12, 1, pFile);
		fread(&m_vVelocity, 12, 1, pFile);
		fread(&m_vRotation, 12, 1, pFile);
		fread(&m_vRotationVelocity, 12, 1, pFile);
		fread(&m_vScale, 12, 1, pFile);
		fread(&m_vScaleVelocity, 12, 1, pFile);
		fread(&m_vRelativePosition, 12, 1, pFile);
		fread(&m_vRelativeRotation, 12, 1, pFile);
		fread(&m_vRelativeScale, 12, 1, pFile);
		fread(&m_eCameraType, 4, 1, pFile);
	}

	void Transform::UpdatePosition()
	{
		m_bUpdatePosition = true;

		Vector3 vPrevPos = m_vPosition;

		if (m_pParentTrasnform)
		{
			m_vPosition = (Matrix::RotationXYZ(m_pParentTrasnform->GetRotation())).TransformCoord(m_vRelativePosition) + m_pParentTrasnform->GetPosition();
		}
		else
		{
			m_vPosition = m_vRelativePosition;
		}

		m_vVelocity += m_vPosition - vPrevPos;

		std::list<Transform*>::iterator iter = m_ChildTransformList.begin();
		std::list<Transform*>::iterator iterEnd = m_ChildTransformList.end();

		for (; iter != iterEnd; ++iter)
		{
			(*iter)->UpdatePosition();
		}
	}

	void Transform::UpdateRelativeRotation()
	{
		m_vRelativeRotation = m_vRotation;

		if (m_pParentTrasnform && m_bInheritParentRotation)
		{
			m_vRelativeRotation -= m_pParentTrasnform->GetRotation();
		}

		std::list<Transform*>::iterator iter = m_ChildTransformList.begin();
		std::list<Transform*>::iterator iterEnd = m_ChildTransformList.end();

		for (; iter != iterEnd; ++iter)
		{
			(*iter)->UpdateRotation();
		}
	}

	void Transform::UpdateRotation()
	{
		m_bUpdateRotation = true;

		m_vRotation = m_vRelativeRotation;

		if (m_pParentTrasnform)
		{
			if (m_bInheritParentRotation)
			{
				m_vRotation += m_pParentTrasnform->GetRotation();
			}

			m_vPosition = (Matrix::RotationXYZ(m_pParentTrasnform->GetRotation())).TransformCoord(m_vRelativePosition) + m_pParentTrasnform->GetPosition();

			m_bUpdatePosition = true;
		}

		std::list<Transform*>::iterator iter = m_ChildTransformList.begin();
		std::list<Transform*>::iterator iterEnd = m_ChildTransformList.end();

		for (; iter != iterEnd; ++iter)
		{
			(*iter)->UpdateRotation();
		}
	}

	void Transform::UpdateRelativeScale()
	{
		m_vRelativeScale = m_vScale;

		if (m_pParentTrasnform)
		{
			m_vRelativeScale /= m_pParentTrasnform->GetScale();
		}

		std::list<Transform*>::iterator iter = m_ChildTransformList.begin();
		std::list<Transform*>::iterator iterEnd = m_ChildTransformList.end();

		for (; iter != iterEnd; ++iter)
		{
			(*iter)->UpdateScale();
		}
	}

	void Transform::UpdateScale()
	{
		m_bUpdateScale = true;
		m_bUpdateWorld = true;

		m_vScale = m_vRelativeScale;

		if (m_pParentTrasnform)
		{
			m_vScale *= m_pParentTrasnform->GetScale();
		}

		std::list<Transform*>::iterator iter = m_ChildTransformList.begin();
		std::list<Transform*>::iterator iterEnd = m_ChildTransformList.end();

		for (; iter != iterEnd; ++iter)
		{
			(*iter)->UpdateScale();
		}
	}

	void Transform::Reset()
	{
		SetPosition({ 0.f, 0.f, 0.f });
		SetRotation({ 0.f, 0.f, 0.f });
		SetScale({ 1.f, 1.f, 1.f });
	}

	void Transform::UpdateRelativePosition()
	{
		m_vRelativePosition = m_vPosition;

		if (m_pParentTrasnform)
		{
			m_vRelativePosition = Matrix::RotationXYZ(m_pParentTrasnform->GetRotation()).Transpose().TransformNormal(m_vPosition - m_pParentTrasnform->GetPosition());
		}

		std::list<Transform*>::iterator iter = m_ChildTransformList.begin();
		std::list<Transform*>::iterator iterEnd = m_ChildTransformList.end();

		for (; iter != iterEnd; ++iter)
		{
			(*iter)->UpdatePosition();
		}
	}

	void Transform::SetX(float _x)
	{
		m_vVelocity.x += _x - m_vPosition.x;

		m_vPosition.x = _x;

		m_bUpdatePosition = true;

		UpdateRelativePosition();
	}

	void Transform::SetY(float _y)
	{
		m_vVelocity.y += _y - m_vPosition.y;

		m_vPosition.y = _y;

		m_bUpdatePosition = true;

		UpdateRelativePosition();
	}

	void Transform::SetZ(float _z)
	{
		m_vVelocity.z += _z - m_vPosition.z;

		m_vPosition.z = _z;

		m_bUpdatePosition = true;

		UpdateRelativePosition();
	}

	void Transform::AddX(float _x)
	{
		m_vVelocity.x += _x;

		m_vPosition.x += _x;

		m_bUpdatePosition = true;

		UpdateRelativePosition();
	}

	void Transform::AddY(float _y)
	{
		m_vVelocity.y += _y;

		m_vPosition.y += _y;

		m_bUpdatePosition = true;

		UpdateRelativePosition();
	}

	void Transform::AddZ(float _z)
	{
		m_vVelocity.z += _z;

		m_vPosition.z += _z;

		m_bUpdatePosition = true;

		UpdateRelativePosition();
	}

	float Transform::GetX() const
	{
		return m_vPosition.x;
	}

	float Transform::GetY() const
	{
		return m_vPosition.y;
	}

	float Transform::GetZ() const
	{
		return m_vPosition.z;
	}

	void Transform::SetDX(float x)
	{
		m_vVelocity.x = x;
	}

	void Transform::SetDY(float y)
	{
		m_vVelocity.y = y;
	}

	void Transform::SetDZ(float z)
	{
		m_vVelocity.z = z;
	}

	void Transform::AddDX(float x)
	{
		m_vVelocity.x += x;
	}

	void Transform::AddDY(float y)
	{
		m_vVelocity.y += y;
	}

	void Transform::AddDZ(float z)
	{
		m_vVelocity.z += z;
	}

	float Transform::GetDX() const
	{
		return m_vVelocity.x;
	}

	float Transform::GetDY() const
	{
		return m_vVelocity.y;
	}

	float Transform::GetDZ() const
	{
		return m_vVelocity.z;
	}

	void Transform::SetRX(float x)
	{
		m_vRotation.x = x;

		m_bUpdateRotation = true;

		UpdateRelativeRotation();
	}

	void Transform::SetRY(float y)
	{
		m_vRotation.y = y;

		m_bUpdateRotation = true;

		UpdateRelativeRotation();
	}

	void Transform::SetRZ(float z)
	{
		m_vRotation.z = z;

		m_bUpdateRotation = true;

		UpdateRelativeRotation();
	}

	void Transform::AddRX(float x)
	{
		m_vRotation.x += x;

		m_bUpdateRotation = true;

		UpdateRelativeRotation();
	}

	void Transform::AddRY(float y)
	{
		m_vRotation.y += y;

		m_bUpdateRotation = true;

		UpdateRelativeRotation();
	}

	void Transform::AddRZ(float z)
	{
		m_vRotation.z += z;

		m_bUpdateRotation = true;

		UpdateRelativeRotation();
	}

	float Transform::GetRX() const
	{
		return m_vRotation.x;
	}

	float Transform::GetRY() const
	{
		return m_vRotation.y;
	}

	float Transform::GetRZ() const
	{
		return m_vRotation.z;
	}

	void Transform::SetDRX(float x)
	{
		m_vRotationVelocity.x = x;
	}

	void Transform::SetDRY(float y)
	{
		m_vRotationVelocity.y = y;
	}

	void Transform::SetDRZ(float z)
	{
		m_vRotationVelocity.z = z;
	}

	void Transform::AddDRX(float x)
	{
		m_vRotationVelocity.x += x;
	}

	void Transform::AddDRY(float y)
	{
		m_vRotationVelocity.y += y;
	}

	void Transform::AddDRZ(float z)
	{
		m_vRotationVelocity.z += z;
	}

	float Transform::GetDRX() const
	{
		return m_vRotationVelocity.x;
	}

	float Transform::GetDRY() const
	{
		return m_vRotationVelocity.y;
	}

	float Transform::GetDRZ() const
	{
		return m_vRotationVelocity.z;
	}

	float Transform::GetRelativeRY() const
	{
		return m_vRelativeRotation.y;
	}

	void Transform::SetRandomPosAndRotation()
	{
		SetX((float)(rand() % 5 - 2));
		SetY((float)(rand() % 5 - 2));
		SetZ((float)(rand() % 5 - 2));
		SetDX((float)(rand() % 50) / 10.f - 2.5f);
		SetDY((float)(rand() % 50) / 10.f - 2.5f);
		SetDZ((float)(rand() % 50) / 10.f - 2.5f);
		SetRX((float)(rand() % 50));
		SetRY((float)(rand() % 50));
		SetRZ((float)(rand() % 50));
		SetDRX((float)(rand() % 50 - 25) / 20.f);
		SetDRY((float)(rand() % 50 - 25) / 20.f);
		SetDRZ((float)(rand() % 50 - 25) / 20.f);
	}

	const Vector3& Transform::GetAxis(AXIS_TYPE type) const
	{
		return m_vAxis[static_cast<int>(type)];
	}

	const Vector3& Transform::GetPosition() const
	{
		return m_vPosition;
	}

	void Transform::SetPosition(const Vector3& pos)
	{
		m_vVelocity += pos - m_vPosition;

		m_vPosition = pos;

		m_bUpdatePosition = true;

		UpdateRelativePosition();
	}

	void Transform::SetPosition(float x, float y, float z)
	{
		SetPosition({ x,y,z });
	}

	void Transform::AddPosition(const Vector3& pos)
	{
		m_vVelocity += pos;

		m_vPosition += pos;

		m_bUpdatePosition = true;

		UpdateRelativePosition();
	}

	void Transform::SetRelativePosition(const Vector3& pos)
	{
		m_vRelativePosition = pos;

		UpdatePosition();
	}

	void Transform::SetRelativePosition(float x, float y, float z)
	{
		SetRelativePosition({ x,y,z });
	}

	void Transform::SetRelativeScale(float x, float y, float z)
	{
		m_vRelativeScale.x = x;
		m_vRelativeScale.y = y;
		m_vRelativeScale.z = z;

		UpdateScale();
	}

	void Transform::SetRelativeRotation(float x, float y, float z)
	{
		SetRelativeRotation({ x,y,z });
	}

	void Transform::SetRelativeRotation(const Vector3& vRotation)
	{
		m_vRelativeRotation = vRotation;

		UpdateRotation();
	}

	void Transform::AddRelativeRX(float fX)
	{
		m_vRelativeRotation.x += fX;

		UpdateRotation();
	}

	void Transform::AddRelativeRY(float fY)
	{
		m_vRelativeRotation.y += fY;

		UpdateRotation();
	}

	void Transform::AddRelativeRZ(float fZ)
	{
		m_vRelativeRotation.z += fZ;

		UpdateRotation();
	}

	const Matrix& Transform::GetTransformMatrix() const
	{
		return m_matTransform;
	}

	void Transform::SetScale(const Vector3& scale)
	{
		m_vScaleVelocity += scale - m_vScale;

		m_vScale = scale;

		m_bUpdateWorld = true;

		UpdateRelativeScale();
	}

	void Transform::SetScale(float x, float y, float z)
	{
		m_vScaleVelocity.x += x - m_vScale.x;
		m_vScaleVelocity.y += y - m_vScale.y;
		m_vScaleVelocity.z += z - m_vScale.z;

		m_vScale.x = x;
		m_vScale.y = y;
		m_vScale.z = z;

		m_bUpdateWorld = true;

		UpdateRelativeScale();
	}

	void Transform::SetRotation(const Vector3& rot)
	{
		m_vRotation = rot;

		m_bUpdateRotation = true;

		UpdateRelativeRotation();
	}

	void Transform::SetRotation(float x, float y, float z)
	{
		SetRotation({ x,y,z });
	}

	const Vector3& Transform::GetRotation() const
	{
		return m_vRotation;
	}

	const Vector3& Transform::GetScale() const
	{
		return m_vScale;
	}

	const Vector3& Transform::GetVelocity() const
	{
		return m_vVelocity;
	}

	const Matrix& Transform::GetRotationMatrix() const
	{
		return m_matRotation;
	}

	const Matrix& Transform::GetRotationTranslationMatrix() const
	{
		return m_matRotationTranslation;
	}

	const Matrix& Transform::GetWV() const
	{
		return m_matWV;
	}

	void Transform::SetVelocity(const Vector3& vVelocity)
	{
		m_vVelocity = vVelocity;
	}

	void Transform::SetAxis(AXIS_TYPE eType, const Vector3& vAxisZ, const Vector3& vUp)
	{
		m_vAxis[static_cast<int>(eType)] = vAxisZ;

		m_vAxis[static_cast<int>(eType)].Normalize();

		m_vAxis[(static_cast<int>(eType) + 1) % static_cast<int>(AXIS_TYPE::END)] = vUp.Cross(m_vAxis[static_cast<int>(eType)]).Normalize();

		m_vAxis[(static_cast<int>(eType) + 2) % static_cast<int>(AXIS_TYPE::END)] = m_vAxis[static_cast<int>(eType)].Cross(m_vAxis[(static_cast<int>(eType) + 1) % static_cast<int>(AXIS_TYPE::END)]);

		SetRotation({ atan2(m_vAxis[static_cast<int>(AXIS_TYPE::Y)].z, m_vAxis[static_cast<int>(AXIS_TYPE::Z)].z),
			atan2(-m_vAxis[static_cast<int>(AXIS_TYPE::X)].z, sqrtf(m_vAxis[static_cast<int>(AXIS_TYPE::Y)].z * m_vAxis[static_cast<int>(AXIS_TYPE::Y)].z + m_vAxis[static_cast<int>(AXIS_TYPE::Z)].z * m_vAxis[static_cast<int>(AXIS_TYPE::Z)].z)),
			atan2(m_vAxis[static_cast<int>(AXIS_TYPE::X)].y, m_vAxis[static_cast<int>(AXIS_TYPE::X)].x) });

		/*m_matRotation.v[0] = m_vAxis[static_cast<int>(AXIS_TYPE::X)];
		m_matRotation.v[1] = m_vAxis[static_cast<int>(AXIS_TYPE::Y)];
		m_matRotation.v[2] = m_vAxis[static_cast<int>(AXIS_TYPE::Z)];

		m_matRotationTranslation = m_matRotation * Matrix::TranslateFromVector(m_vPosition);

		m_matTransform = Matrix::Scaling(m_vScale) * m_matRotationTranslation * m_matParent;*/
	}

	void Transform::SetParentMatrix(const Matrix& matParent, int iJointIndex, std::shared_ptr<class StructuredBuffer> pBuffer)
	{
		m_tBuffer.matJoint = matParent;

		m_bUpdateWorld = true;

		//m_tBuffer.iJointSocket = iJointIndex;
		//m_pJointSequenceBuffer = pBuffer;
	}
	void Transform::SetRotationTranslationMatrix(const Matrix& mat)
	{
		m_matRotationTranslation = mat;

		m_bUpdateWorld = true;
	}
	void Transform::UpdateCameraRelateMatrix(std::shared_ptr<Camera> pCamera)
	{
		m_tBuffer.matView = pCamera->GetView();

		m_tBuffer.matProj = pCamera->GetProjectMatrix();

		m_tBuffer.matProj.Transpose();

		const Matrix& matWorld = m_matParent * m_matTransform;

		m_matWV = matWorld * m_tBuffer.matView;

		m_tBuffer.matWorldView = m_matWV;

		m_tBuffer.matWorldView.Transpose();

		m_tBuffer.matWorldViewProject = matWorld * pCamera->GetViewProject();

		m_tBuffer.matWorldViewProject.Transpose();

		m_tBuffer.matView.Transpose();
	}
}