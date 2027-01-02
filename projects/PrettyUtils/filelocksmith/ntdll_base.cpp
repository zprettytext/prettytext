#include "ntdll_base.hpp"

#include <stdexcept>

namespace filelocksmith::detail {

Ntdll::Ntdll()
{
    m_module = GetModuleHandleW(L"ntdll.dll");
    if (m_module == nullptr)
    {
        throw std::runtime_error("GetModuleHandleW returned null for ntdll.dll");
    }

    m_NtQuerySystemInformation = reinterpret_cast<NtQuerySystemInformation_t>(
        GetProcAddress(m_module, "NtQuerySystemInformation"));
    if (m_NtQuerySystemInformation == nullptr)
    {
        throw std::runtime_error("GetProcAddress returned null for NtQuerySystemInformation");
    }

    m_NtQueryObject = reinterpret_cast<NtQueryObject_t>(GetProcAddress(m_module, "NtQueryObject"));
    if (m_NtQueryObject == nullptr)
    {
        throw std::runtime_error("GetProcAddress returned null for NtQueryObject");
    }
}

NTSTATUS Ntdll::NtQuerySystemInformation(
    ULONG SystemInformationClass,
    PVOID SystemInformation,
    ULONG SystemInformationLength,
    PULONG ReturnLength)
{
    return m_NtQuerySystemInformation(
        SystemInformationClass, SystemInformation, SystemInformationLength, ReturnLength);
}

NTSTATUS Ntdll::NtQueryObject(
    HANDLE ObjectHandle,
    ULONG ObjectInformationClass,
    PVOID ObjectInformation,
    ULONG ObjectInformationLength,
    PULONG ReturnLength)
{
    return m_NtQueryObject(
        ObjectHandle, ObjectInformationClass, ObjectInformation, ObjectInformationLength, ReturnLength);
}

} // namespace filelocksmith::detail
