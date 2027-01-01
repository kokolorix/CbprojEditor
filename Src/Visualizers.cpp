#include "Visualizers.h"

#include <algorithm>
#include <cwctype>
#include <optional>

#include "Xml.h"

namespace {

using debug::Visualizer;

constexpr std::string_view kBuiltIn = R"(<AutoVisualizer>
  <Type Name="System::Classes::TStringList">
    <DisplayString>{{Count={FCount}}}</DisplayString>
    <Expand><IndexListItems><Size>FCount</Size><ValueNode>FList[$i].FString</ValueNode></IndexListItems></Expand>
  </Type>
  <Type Name="System::Classes::TList">
    <DisplayString>{{Count={FCount}}}</DisplayString>
    <Expand><IndexListItems><Size>FCount</Size><ValueNode>FList[$i]</ValueNode></IndexListItems></Expand>
  </Type>
  <Type Name="System::Generics::Collections::TList__1&lt;*&gt;">
    <DisplayString>{{Count={FListHelper.FCount}}}</DisplayString>
    <Expand><IndexListItems><Size>FListHelper.FCount</Size><ValueNode>FItems[$i]</ValueNode></IndexListItems></Expand>
  </Type>
</AutoVisualizer>)";

std::wstring WithoutSpaces(std::wstring_view text)
{
    std::wstring result(text);
    std::erase_if(result, [](wchar_t c) { return std::iswspace(c) != 0; });
    return result;
}

/// With "*" in the pattern for any text.
bool MatchesPattern(std::wstring_view pattern, std::wstring_view text)
{
    size_t p = 0;
    size_t t = 0;
    size_t star  = pattern.npos;
    size_t after = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == L'*') {
            star  = p++;
            after = t;
        } else if (p < pattern.size() && pattern[p] == text[t]) {
            ++p;
            ++t;
        } else if (star != pattern.npos) {
            p = star + 1;
            t = ++after;
        } else {
            return false;
        }
    }
    return pattern.find_first_not_of(L'*', p) == pattern.npos;
}

std::optional<Visualizer::Part> ReadPart(const xml::Node& node)
{
    using Kind = Visualizer::Part::Kind;
    Visualizer::Part part;
    part.name      = node.Attribute(L"Name");
    part.condition = node.Attribute(L"Condition");
    part.size      = node.ChildText(L"Size");
    part.value     = node.ChildText(L"ValueNode");
    if (node.name == L"Item") {
        part.value = node.text;
    } else if (node.name == L"ExpandedItem") {
        part.kind  = Kind::Expanded;
        part.value = node.text;
    } else if (node.name == L"ArrayItems") {
        part.kind  = Kind::Array;
        part.first = node.ChildText(L"ValuePointer");
    } else if (node.name == L"IndexListItems") {
        part.kind = Kind::Indexed;
    } else if (node.name == L"LinkedListItems") {
        part.kind  = Kind::Linked;
        part.first = node.ChildText(L"HeadPointer");
        part.next  = node.ChildText(L"NextPointer");
    } else {
        return std::nullopt;
    }
    return part;
}

} // namespace

namespace debug {

bool Visualizer::Matches(std::wstring_view className) const
{
    const std::wstring name = WithoutSpaces(className);
    return std::ranges::any_of(classes, [&name](const std::wstring& pattern) { return MatchesPattern(pattern, name); });
}

std::vector<Visualizer> ParseVisualizers(std::string_view bytes)
{
    std::vector<Visualizer> result;
    for (const xml::Node& type : xml::Parse(bytes).children) {
        if (type.name != L"Type" || type.Attribute(L"Name").empty()) {
            continue;
        }
        Visualizer visualizer;
        visualizer.classes.push_back(WithoutSpaces(type.Attribute(L"Name")));
        for (const xml::Node& node : type.children) {
            if (node.name == L"AlternativeType" && !node.Attribute(L"Name").empty()) {
                visualizer.classes.push_back(WithoutSpaces(node.Attribute(L"Name")));
            } else if (node.name == L"DisplayString") {
                visualizer.texts.push_back({std::wstring(node.Attribute(L"Condition")), node.text});
            } else if (node.name == L"Expand") {
                visualizer.hideRaw = node.Attribute(L"HideRawView") == L"true" || node.Attribute(L"HideRawView") == L"1";
                for (const xml::Node& child : node.children) {
                    if (std::optional<Visualizer::Part> part = ReadPart(child)) {
                        visualizer.parts.push_back(std::move(*part));
                    }
                }
            }
        }
        result.push_back(std::move(visualizer));
    }
    return result;
}

const std::vector<Visualizer>& BuiltInVisualizers()
{
    static const std::vector<Visualizer> visualizers = ParseVisualizers(kBuiltIn);
    return visualizers;
}

} // namespace debug
