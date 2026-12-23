#ifndef	QueryHelper_included
#define	QueryHelper_included
#pragma once

//	Implementation

#if defined(USE_DX11)

IC HRESULT CreateQuery ( ID3DQuery **ppQuery, D3DQUERYTYPE Type)
{
	D3D_QUERY_DESC	desc;
	desc.MiscFlags = 0;

	switch (Type)
	{
	case D3DQUERYTYPE_OCCLUSION:
		desc.Query = D3D_QUERY_OCCLUSION;
		break;
	default:
		VERIFY(!"No default.");
	}

	return HW.pDevice->CreateQuery( &desc, ppQuery);
}

IC HRESULT GetData( ID3DQuery *pQuery, void *pData, UINT DataSize, UINT Flags = 0 )
{
	//	Use D3Dxx_ASYNC_GETDATA_DONOTFLUSH for prevent flushing
	return HW.pContext->GetData(pQuery, pData, DataSize, Flags);
}

IC HRESULT BeginQuery( ID3DQuery *pQuery)
{
	HW.pContext->Begin(pQuery);
	return S_OK;
}

IC HRESULT EndQuery( ID3DQuery *pQuery)
{
	HW.pContext->End(pQuery);
	return S_OK;
}

#elif defined(USE_DX10)

IC HRESULT CreateQuery(ID3DQuery** ppQuery, D3DQUERYTYPE Type)
{
	D3D_QUERY_DESC desc;
	desc.MiscFlags = 0;

	switch (Type)
	{
	case D3DQUERYTYPE_OCCLUSION:
		desc.Query = D3D_QUERY_OCCLUSION;
		break;
	default:
		VERIFY(!"No default.");
	}

	return HW.pDevice->CreateQuery(&desc, ppQuery);
}

IC HRESULT GetData(ID3DQuery* pQuery, void* pData, UINT DataSize, UINT Flags = 0)
{
	//	Use D3Dxx_ASYNC_GETDATA_DONOTFLUSH for prevent flushing
	return pQuery->GetData(pData, DataSize, Flags);
}

IC HRESULT BeginQuery(ID3DQuery* pQuery)
{
	pQuery->Begin();
	return S_OK;
}

IC HRESULT EndQuery(ID3DQuery* pQuery)
{
    pQuery->End();
    return S_OK;
}
#elif defined(USE_VK)

IC HRESULT CreateQuery(ID3DQuery** ppQuery, D3DQUERYTYPE Type)
{
	if (!ppQuery) return E_INVALIDARG;
	*ppQuery = nullptr;
	if (Type == D3DQUERYTYPE_OCCLUSION)
	{
		uint32_t slot = HW.vk_AllocOccqSlot();
		if (slot != CHW::VK_OCCQ_INVALID)
			*ppQuery = reinterpret_cast<ID3DQuery*>(static_cast<uintptr_t>(slot + 1));
	}
	return S_OK;
}

IC void DestroyQuery(ID3DQuery*& pQuery)
{
	if (!pQuery) return;
	uint32_t slot = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pQuery) - 1);
	HW.vk_FreeOccqSlot(slot);
	pQuery = nullptr;
}

IC HRESULT GetData(ID3DQuery* pQuery, void* pData, UINT DataSize, UINT Flags = 0)
{
	if (!pQuery)
	{
		if (pData && DataSize >= sizeof(u64))
			*reinterpret_cast<u64*>(pData) = 0xFFFFFFFFull;
		else if (pData && DataSize >= sizeof(u32))
			*reinterpret_cast<u32*>(pData) = 0xFFFFFFFFu;
		return S_OK;
	}
	uint32_t slot = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pQuery) - 1);
	return HW.vk_GetOccqData(slot, pData, DataSize, Flags);
}

IC HRESULT BeginQuery(ID3DQuery* pQuery)
{
	if (!pQuery) return S_OK;
	uint32_t slot = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pQuery) - 1);
	HW.vk_BeginOccq(slot);
	return S_OK;
}

IC HRESULT EndQuery(ID3DQuery* pQuery)
{
	if (!pQuery) return S_OK;
	uint32_t slot = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pQuery) - 1);
	HW.vk_EndOccq(slot);
	return S_OK;
}

#else	//	USE_DX10

IC HRESULT CreateQuery ( ID3DQuery **ppQuery, D3DQUERYTYPE Type)
{
	return HW.pDevice->CreateQuery(Type, ppQuery);
}

IC HRESULT GetData( ID3DQuery *pQuery, void *pData, UINT DataSize, UINT Flags = 0 )
{
	return pQuery->GetData( pData, DataSize, D3DGETDATA_FLUSH);
}

IC HRESULT BeginQuery( ID3DQuery *pQuery)
{
	return pQuery->Issue( D3DISSUE_BEGIN);
}

IC HRESULT EndQuery( ID3DQuery *pQuery)
{
	return pQuery->Issue( D3DISSUE_END);
}

#endif	//	USE_DX10

#endif	//	QueryHelper_included
