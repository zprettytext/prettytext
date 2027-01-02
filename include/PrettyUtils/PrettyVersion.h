#pragma once

/*
MAJOR.MINOR.TAG.DATE
*/
#define CLIENT_VERSION			"0.7.5.389"
#define CLIENT_VERSION_CODE		"0"
#define CLIENT_VERSION_L		_T("0.7.5.389")
#define CLIENT_DISPLAY_VERSION	"0.7.5.389"
#define CLIENT_MSI_VERSION_L	_T("0.7.5.389")

#define BIN_VERSION				"0.7.5.389"
#define BIN_VERSION_RAW		0,7,5,389

#define BIN_PRODUCT_NAME	"PrettyText"
#define BIN_COMPANY_NAME	"PrettyText, Inc."
#define BIN_LEGAL_COPYRIGHT	"PrettyText. All rights reserved."

#define GIT_COMMIT_HASH     "46c70951e92d7bbffe7681b4fc2b71164886f38c"
#define GIT_BRANCH          "1005"
#define GIT_COMMIT_HASH_L   _T("46c70951e92d7bbffe7681b4fc2b71164886f38c")
#define GIT_BRANCH_L        _T("1005")
#define BUILD_TIME          "2026-12-30 08:16:55"
#define BUILD_TIME_L        _T("2026-12-30 08:16:55")



#define VERSION_BLOCK_V					\
	FILEVERSION		BIN_VERSION_RAW		\
	PRODUCTVERSION		BIN_VERSION_RAW

#define VERSION_BLOCK_INFO				\
	VALUE "Comments",			BIN_COMPANY_NAME	\
	VALUE "CompanyName",		BIN_COMPANY_NAME	\
	VALUE "FileVersion",		BIN_VERSION			\
	VALUE "InternalName",		BIN_PRODUCT_NAME	\
	VALUE "LegalCopyright",		BIN_LEGAL_COPYRIGHT	\
	VALUE "LegalTrademarks",	BIN_COMPANY_NAME	\
	VALUE "ProductName",		BIN_PRODUCT_NAME	\
	VALUE "ProductVersion",		BIN_VERSION	\

#define  PrettyTextAppName "prettytext"
#define  PrettyQUickAppName "prettyquick"
