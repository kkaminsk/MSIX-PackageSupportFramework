#pragma once
#include <string>
#include <assert.h>

void Log(const char fmt[], ...) noexcept
{
	std::string str;
	str.resize(256);

	va_list args;
	va_start(args, fmt);
	int count = std::vsnprintf(str.data(), str.size() + 1, fmt, args);
	va_end(args);

	if (count > static_cast<int>(str.size()))
	{
		str.resize(count);

		va_list args2;
		va_start(args2, fmt);
		count = std::vsnprintf(str.data(), str.size() + 1, fmt, args2);
		va_end(args2);
	}

	// vsnprintf fails for a wide string argument (%ls) that has a character the C locale cannot convert.
	// Write the format string alone then; resizing to a negative count would end the process.
	if (count < 0)
	{
		::OutputDebugStringA(fmt);
		return;
	}

	str.resize(count);
	::OutputDebugStringA(str.c_str());
}
void LogString(const char name[], const char value[]) noexcept
{
	Log("\t%s=%s\n", name, value);
}
void LogString(const char name[], const wchar_t value[]) noexcept
{
	// Not through Log and "%ls": that conversion fails for a character outside the C locale,
	// such as a typographic apostrophe in a path, and the value would be lost.
	std::wstring text = L"\t";
	for (const char* character = name; *character; ++character)
	{
		text.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*character)));
	}
	text.append(L"=").append(value).append(L"\n");
	::OutputDebugStringW(text.c_str());
}