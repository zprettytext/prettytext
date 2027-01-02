#include "pch.h"
#include "SearchResultPresenter.h"
#include <gtest/gtest.h>

// Helper function to reconstruct the displayed string for easy comparison
std::string reconstruct_string(const std::vector<DisplaySegment>& segments) {
    std::string result;
    for (const auto& segment : segments) {
        switch (segment.type) {
            case SegmentType::Context:
                result += segment.text;
                break;
            case SegmentType::Match:
                result += "<strong>" + segment.text + "</strong>";
                break;
            case SegmentType::Fold:
                result += " ... ";
                break;
        }
    }
    return result;
}


TEST(SearchResultPresenterTest, NoMatches) {
    SearchResultPresenter presenter;
    std::string text = "This is a long text without any matches.";
    std::vector<SearchMatch> results = {};
    auto segments = presenter.process(text, results);
    EXPECT_TRUE(segments.empty());
}

TEST(SearchResultPresenterTest, SingleMatchInMiddle) {
    SearchResultPresenter presenter;
    std::string text = "This is a long text, and we are looking for a specific word. This is the word we want to find. And this is some text after it.";
    std::vector<SearchMatch> results = {{63, 4}}; // "word"
    auto segments = presenter.process(text, results);

    ASSERT_EQ(segments.size(), 3);
    EXPECT_EQ(segments[0].type, SegmentType::Context);
    EXPECT_EQ(segments[0].text, "This is a long text, and we are looking for a specific word. This is the ");
    
    EXPECT_EQ(segments[1].type, SegmentType::Match);
    EXPECT_EQ(segments[1].text, "word");
    EXPECT_EQ(segments[1].originalOffset.value(), 63);

    EXPECT_EQ(segments[2].type, SegmentType::Context);
    EXPECT_EQ(segments[2].text, " we want to find. And this is some text after it.");
}

TEST(SearchResultPresenterTest, SingleMatchAtStart) {
    SearchResultPresenter presenter;
    std::string text = "word at the beginning of the text.";
    std::vector<SearchMatch> results = {{0, 4}}; // "word"
    auto segments = presenter.process(text, results);

    ASSERT_EQ(segments.size(), 2);
    EXPECT_EQ(segments[0].type, SegmentType::Match);
    EXPECT_EQ(segments[0].text, "word");
    EXPECT_EQ(segments[1].type, SegmentType::Context);
    EXPECT_EQ(segments[1].text, " at the beginning of the text.");
}

TEST(SearchResultPresenterTest, SingleMatchAtEnd) {
    SearchResultPresenter presenter;
    std::string text(200, 'a');
    text += "xyz";
    std::vector<SearchMatch> results = {{200, 3}}; // "xyz"
    auto segments = presenter.process(text, results);

    ASSERT_EQ(segments.size(), 2);
    EXPECT_EQ(segments[0].type, SegmentType::Context);
    EXPECT_EQ(segments[0].text, std::string(100, 'a'));
    EXPECT_EQ(segments[1].type, SegmentType::Match);
    EXPECT_EQ(segments[1].text, "xyz");
}


TEST(SearchResultPresenterTest, TwoNearbyMatchesMerged) {
    SearchResultPresenter presenter;
    std::string text = "First match is here, and not too far away is the second match.";
    std::vector<SearchMatch> results = {{0, 5}, {51, 6}}; // "First", "second"
    auto segments = presenter.process(text, results);

    ASSERT_EQ(segments.size(), 3);
    EXPECT_EQ(segments[0].type, SegmentType::Match);
    EXPECT_EQ(segments[0].text, "First");

    EXPECT_EQ(segments[1].type, SegmentType::Context);
    EXPECT_EQ(segments[1].text, " match is here, and not too far away is the ");

    EXPECT_EQ(segments[2].type, SegmentType::Match);
    EXPECT_EQ(segments[2].text, "second");
}

TEST(SearchResultPresenterTest, TwoFarApartMatchesFolded) {
    SearchResultPresenter presenter;
    std::string text = "Start. " + std::string(200, 'a') + " Middle. " + std::string(200, 'b') + " End.";
    std::vector<SearchMatch> results = {{0, 5}, {text.length() - 4, 3}}; // "Start", "End"
    auto segments = presenter.process(text, results);

    ASSERT_EQ(segments.size(), 5);

    // First block
    EXPECT_EQ(segments[0].type, SegmentType::Match);
    EXPECT_EQ(segments[0].text, "Start");
    EXPECT_EQ(segments[1].type, SegmentType::Context);
    EXPECT_EQ(segments[1].text, ". " + std::string(100, 'a'));

    // Fold segment
    EXPECT_EQ(segments[2].type, SegmentType::Fold);

    // Second block
    EXPECT_EQ(segments[3].type, SegmentType::Context);
    EXPECT_EQ(segments[4].type, SegmentType::Match);
    EXPECT_EQ(segments[4].text, "End");
}

TEST(SearchResultPresenterTest, OverlappingMatches) {
    SearchResultPresenter presenter;
    std::string text = "This is a test of overlapping matches where one match is very close to another match.";
    std::vector<SearchMatch> results = {{15, 11}, {27, 7}}; // "overlapping", "matches"
    auto segments = presenter.process(text, results);

    // Should be merged into one block
    ASSERT_EQ(segments.size(), 4);
    EXPECT_EQ(segments[0].type, SegmentType::Context);
    EXPECT_EQ(segments[0].text, "This is a test of ");

    EXPECT_EQ(segments[1].type, SegmentType::Match);
    EXPECT_EQ(segments[1].text, "overlapping");

    EXPECT_EQ(segments[2].type, SegmentType::Context);
    EXPECT_EQ(segments[2].text, " ");

    EXPECT_EQ(segments[3].type, SegmentType::Match);
    EXPECT_EQ(segments[3].text, "matches");
}
//--gtest_filter=SearchResultPresenterTest.*
TEST(SearchResultPresenterTest, MultipleMatchesSorted) {
    SearchResultPresenter presenter;
    std::string text = "This text has a second match and also a first match.";
    std::vector<SearchMatch> results = {
        {42, 5}, // "first"
        {16, 6}  // "second"
    };
    // The presenter should sort them internally.
    auto segments = presenter.process(text, results);

    ASSERT_EQ(segments.size(), 3);
    EXPECT_EQ(segments[0].type, SegmentType::Match);
    EXPECT_EQ(segments[0].text, "second");
    EXPECT_EQ(segments[2].type, SegmentType::Match);
    EXPECT_EQ(segments[2].text, "first");
}

TEST(SearchResultPresenterTest, UTF8CharacterBoundary) {
    SearchResultPresenter presenter;
    // Each Chinese character is 3 bytes. "你好世界" = 12 bytes.
    std::string text = std::string(110, ' ') + "你好世界"; 
    std::vector<SearchMatch> results = {{110, 12}};
    auto segments = presenter.process(text, results);

    // The context should start at byte 10, not 10, to respect the 100-byte context rule.
    // The findCharBoundary_UTF8 should not break anything here as all chars are single-byte.
    ASSERT_EQ(segments.size(), 2);
    EXPECT_EQ(segments[0].type, SegmentType::Context);
    EXPECT_EQ(segments[0].text.length(), 100); // 110 - 100 = 10
    EXPECT_EQ(segments[0].text, std::string(100, ' '));

    EXPECT_EQ(segments[1].type, SegmentType::Match);
    EXPECT_EQ(segments[1].text, "你好世界");
}

TEST(SearchResultPresenterTest, ContextDoesNotExceedTextBounds) {
    SearchResultPresenter presenter;
    std::string text = "short text with a match";
    std::vector<SearchMatch> results = {{18, 5}}; // "match"
    auto segments = presenter.process(text, results);

    ASSERT_EQ(segments.size(), 2);
    EXPECT_EQ(segments[0].type, SegmentType::Context);
    EXPECT_EQ(segments[0].text, "short text with a "); // Context starts at 0, not a negative index
    EXPECT_EQ(segments[1].type, SegmentType::Match);
    EXPECT_EQ(segments[1].text, "match");
}
