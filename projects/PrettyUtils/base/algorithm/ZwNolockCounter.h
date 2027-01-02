#pragma once
#include <atomic>
class ZwNolockCounter
{
public:
	ZwNolockCounter(unsigned int nCabcity)
	{
		m_nAdd = 0;
		m_nDec = 0;
		m_nCabcity = nCabcity;
	}
	~ZwNolockCounter(){}
	void Add(int nCount = 1)
	{
		m_nAdd.fetch_add((unsigned int)nCount, std::memory_order_release);
	}
	void Dec(int nCount = 1)
	{
		m_nDec.fetch_add((unsigned int)nCount, std::memory_order_release);
	}
	unsigned int  Capcity()
	{
		return m_nCabcity;
	}
	unsigned int  GetSize()
	{
		return m_nAdd.load(std::memory_order_acquire) - m_nDec.load(std::memory_order_acquire);
	}
	unsigned int  GetFree()
	{
		return m_nCabcity - GetSize();
	}
	unsigned int  GetWritePos()
	{
		return m_nAdd.load(std::memory_order_acquire) % m_nCabcity;
	}
	unsigned int  GetReadPos()
	{
		return m_nDec.load(std::memory_order_acquire) % m_nCabcity;
	}
	void Init(unsigned int nCabcity)
	{
		m_nCabcity = nCabcity;
		m_nAdd = 0;
		m_nDec = 0;
	}
    void Reset()
    {
        m_nAdd = 0;
        m_nDec = 0;
    }
private:
	unsigned int 	m_nCabcity;
	std::atomic<unsigned int>  m_nAdd;
	std::atomic<unsigned int>  m_nDec;
};
