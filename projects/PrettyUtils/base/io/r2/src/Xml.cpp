#include "Internal.h"

#include <tinyxml2.h>

#include <string>

namespace r2::detail {

namespace {

using tinyxml2::XMLElement;
using tinyxml2::XMLDocument;

std::string NodeText(const XMLElement* element) {
    if (element == nullptr) return {};
    const char* text = element->GetText();
    return text != nullptr ? std::string(text) : std::string{};
}

const XMLElement* Child(const XMLElement* parent, const char* name) {
    return parent != nullptr ? parent->FirstChildElement(name) : nullptr;
}

std::string ChildText(const XMLElement* parent, const char* name) {
    return NodeText(Child(parent, name));
}

int ChildInt(const XMLElement* parent, const char* name, int fallback = 0) {
    const XMLElement* element = Child(parent, name);
    if (element == nullptr) return fallback;
    int value = fallback;
    return element->QueryIntText(&value) == tinyxml2::XML_SUCCESS ? value : fallback;
}

bool ChildBool(const XMLElement* parent, const char* name, bool fallback = false) {
    const std::string text = ChildText(parent, name);
    if (text.empty()) return fallback;
    return text == "true" || text == "1" || text == "True" || text == "TRUE";
}

Error ParseError(const std::string& message) {
    return Error(ErrorCode::XmlParseError, message);
}

bool Load(const std::string& xml, XMLDocument& document) {
    if (xml.empty()) return false;
    return document.Parse(xml.c_str(), xml.size()) == tinyxml2::XML_SUCCESS;
}

} // namespace

bool ParseErrorXml(const std::string& xml, std::string& code, std::string& message,
                   std::string& requestId) {
    XMLDocument document;
    if (!Load(xml, document)) return false;
    const XMLElement* root = document.FirstChildElement("Error");
    if (root == nullptr) {
        root = document.RootElement();
        if (root == nullptr || std::string(root->Name()) != "Error") return false;
    }
    code = ChildText(root, "Code");
    message = ChildText(root, "Message");
    requestId = ChildText(root, "RequestId");
    if (requestId.empty()) requestId = ChildText(root, "RequestID");
    return true;
}

Result<ListBucketsResult> ParseListBuckets(const std::string& xml) {
    XMLDocument document;
    if (!Load(xml, document)) return ParseError("malformed ListBuckets response");
    const XMLElement* root = document.RootElement();
    if (root == nullptr) return ParseError("empty ListBuckets response");

    ListBucketsResult result;
    if (const XMLElement* owner = Child(root, "Owner")) {
        result.ownerId = ChildText(owner, "ID");
        result.ownerDisplayName = ChildText(owner, "DisplayName");
    }
    if (const XMLElement* buckets = Child(root, "Buckets")) {
        for (const XMLElement* node = buckets->FirstChildElement("Bucket"); node != nullptr;
             node = node->NextSiblingElement("Bucket")) {
            BucketInfo info;
            info.name = ChildText(node, "Name");
            info.creationDate = ChildText(node, "CreationDate");
            result.buckets.push_back(std::move(info));
        }
    }
    return result;
}

Result<ListObjectsResult> ParseListObjects(const std::string& xml) {
    XMLDocument document;
    if (!Load(xml, document)) return ParseError("malformed ListObjects response");
    const XMLElement* root = document.RootElement();
    if (root == nullptr) return ParseError("empty ListObjects response");

    ListObjectsResult result;
    result.bucket = ChildText(root, "Name");
    result.prefix = ChildText(root, "Prefix");
    result.delimiter = ChildText(root, "Delimiter");
    result.encodingType = ChildText(root, "EncodingType");
    result.continuationToken = ChildText(root, "ContinuationToken");
    result.nextContinuationToken = ChildText(root, "NextContinuationToken");
    result.startAfter = ChildText(root, "StartAfter");
    result.marker = ChildText(root, "Marker");
    result.nextMarker = ChildText(root, "NextMarker");
    result.maxKeys = ChildInt(root, "MaxKeys");
    result.keyCount = ChildInt(root, "KeyCount");
    result.isTruncated = ChildBool(root, "IsTruncated");

    const bool urlEncoded = ToLowerAscii(result.encodingType) == "url";

    for (const XMLElement* node = root->FirstChildElement("Contents"); node != nullptr;
         node = node->NextSiblingElement("Contents")) {
        ObjectInfo info;
        info.key = ChildText(node, "Key");
        if (urlEncoded) info.key = UriDecode(info.key);
        info.lastModified = ChildText(node, "LastModified");
        info.etag = StripQuotes(ChildText(node, "ETag"));
        info.size = ParseUint64(ChildText(node, "Size"));
        info.storageClass = ChildText(node, "StorageClass");
        result.objects.push_back(std::move(info));
    }

    for (const XMLElement* node = root->FirstChildElement("CommonPrefixes"); node != nullptr;
         node = node->NextSiblingElement("CommonPrefixes")) {
        std::string prefix = ChildText(node, "Prefix");
        if (urlEncoded) prefix = UriDecode(prefix);
        result.commonPrefixes.push_back(std::move(prefix));
    }
    return result;
}

Result<MultipartUpload> ParseInitiateMultipartUpload(const std::string& xml, const std::string& bucket,
                                                     const std::string& key) {
    XMLDocument document;
    if (!Load(xml, document)) return ParseError("malformed CreateMultipartUpload response");
    const XMLElement* root = document.RootElement();
    if (root == nullptr) return ParseError("empty CreateMultipartUpload response");

    MultipartUpload upload;
    upload.bucket = ChildText(root, "Bucket");
    upload.key = ChildText(root, "Key");
    upload.uploadId = ChildText(root, "UploadId");
    if (upload.bucket.empty()) upload.bucket = bucket;
    if (upload.key.empty()) upload.key = key;
    if (upload.uploadId.empty()) return ParseError("CreateMultipartUpload response has no UploadId");
    return upload;
}

Result<CompleteMultipartUploadResult> ParseCompleteMultipartUpload(const std::string& xml,
                                                                   const std::string& bucket,
                                                                   const std::string& key) {
    XMLDocument document;
    if (!Load(xml, document)) return ParseError("malformed CompleteMultipartUpload response");
    const XMLElement* root = document.RootElement();
    if (root == nullptr) return ParseError("empty CompleteMultipartUpload response");

    CompleteMultipartUploadResult result;
    result.location = ChildText(root, "Location");
    result.bucket = ChildText(root, "Bucket");
    result.key = ChildText(root, "Key");
    result.etag = StripQuotes(ChildText(root, "ETag"));
    if (result.bucket.empty()) result.bucket = bucket;
    if (result.key.empty()) result.key = key;
    return result;
}

Result<ListPartsResult> ParseListParts(const std::string& xml) {
    XMLDocument document;
    if (!Load(xml, document)) return ParseError("malformed ListParts response");
    const XMLElement* root = document.RootElement();
    if (root == nullptr) return ParseError("empty ListParts response");

    ListPartsResult result;
    result.bucket = ChildText(root, "Bucket");
    result.key = ChildText(root, "Key");
    result.uploadId = ChildText(root, "UploadId");
    result.storageClass = ChildText(root, "StorageClass");
    result.partNumberMarker = ChildInt(root, "PartNumberMarker");
    result.nextPartNumberMarker = ChildInt(root, "NextPartNumberMarker");
    result.maxParts = ChildInt(root, "MaxParts");
    result.isTruncated = ChildBool(root, "IsTruncated");

    for (const XMLElement* node = root->FirstChildElement("Part"); node != nullptr;
         node = node->NextSiblingElement("Part")) {
        PartInfo part;
        part.partNumber = ChildInt(node, "PartNumber");
        part.size = ParseUint64(ChildText(node, "Size"));
        part.etag = StripQuotes(ChildText(node, "ETag"));
        part.lastModified = ChildText(node, "LastModified");
        result.parts.push_back(std::move(part));
    }
    return result;
}

Result<ListMultipartUploadsResult> ParseListMultipartUploads(const std::string& xml) {
    XMLDocument document;
    if (!Load(xml, document)) return ParseError("malformed ListMultipartUploads response");
    const XMLElement* root = document.RootElement();
    if (root == nullptr) return ParseError("empty ListMultipartUploads response");

    ListMultipartUploadsResult result;
    result.bucket = ChildText(root, "Bucket");
    result.prefix = ChildText(root, "Prefix");
    result.delimiter = ChildText(root, "Delimiter");
    result.keyMarker = ChildText(root, "KeyMarker");
    result.uploadIdMarker = ChildText(root, "UploadIdMarker");
    result.nextKeyMarker = ChildText(root, "NextKeyMarker");
    result.nextUploadIdMarker = ChildText(root, "NextUploadIdMarker");
    result.maxUploads = ChildInt(root, "MaxUploads");
    result.isTruncated = ChildBool(root, "IsTruncated");

    for (const XMLElement* node = root->FirstChildElement("Upload"); node != nullptr;
         node = node->NextSiblingElement("Upload")) {
        MultipartUploadInfo info;
        info.key = ChildText(node, "Key");
        info.uploadId = ChildText(node, "UploadId");
        info.initiated = ChildText(node, "Initiated");
        info.storageClass = ChildText(node, "StorageClass");
        result.uploads.push_back(std::move(info));
    }
    for (const XMLElement* node = root->FirstChildElement("CommonPrefixes"); node != nullptr;
         node = node->NextSiblingElement("CommonPrefixes")) {
        result.commonPrefixes.push_back(ChildText(node, "Prefix"));
    }
    return result;
}

Result<CopyObjectResult> ParseCopyObjectResult(const std::string& xml) {
    XMLDocument document;
    if (!Load(xml, document)) return ParseError("malformed CopyObject response");
    const XMLElement* root = document.RootElement();
    if (root == nullptr) return ParseError("empty CopyObject response");

    CopyObjectResult result;
    result.etag = StripQuotes(ChildText(root, "ETag"));
    result.lastModified = ChildText(root, "LastModified");
    result.sourceVersionId = ChildText(root, "x-amz-copy-source-version-id");
    if (result.sourceVersionId.empty()) {
        result.sourceVersionId = ChildText(root, "x-oss-copy-source-version-id");
    }
    return result;
}

Result<DeleteObjectsResult> ParseDeleteObjects(const std::string& xml) {
    XMLDocument document;
    if (!Load(xml, document)) return ParseError("malformed DeleteObjects response");
    const XMLElement* root = document.RootElement();
    if (root == nullptr) return ParseError("empty DeleteObjects response");

    DeleteObjectsResult result;
    for (const XMLElement* node = root->FirstChildElement("Deleted"); node != nullptr;
         node = node->NextSiblingElement("Deleted")) {
        ++result.deletedCount;
    }
    for (const XMLElement* node = root->FirstChildElement("Error"); node != nullptr;
         node = node->NextSiblingElement("Error")) {
        DeleteError error;
        error.key = ChildText(node, "Key");
        error.code = ChildText(node, "Code");
        error.message = ChildText(node, "Message");
        result.errors.push_back(std::move(error));
    }
    return result;
}

Result<std::string> ParseBucketLocation(const std::string& xml) {
    XMLDocument document;
    if (!Load(xml, document)) return ParseError("malformed GetBucketLocation response");
    const XMLElement* root = document.RootElement();
    if (root == nullptr) return ParseError("empty GetBucketLocation response");
    return NodeText(root);
}

} // namespace r2::detail
