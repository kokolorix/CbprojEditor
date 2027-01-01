#include "Documents.h"

#include <algorithm>
#include <functional>
#include <numeric>
#include <utility>

#include "Project.h"

size_t Documents::Find(const std::filesystem::path& path) const
{
    const auto found = std::ranges::find_if(
        documents_, [&path](const Document& document) { return EqualNoCase(document.path.native(), path.native()); });
    return found == documents_.end() ? kNone : static_cast<size_t>(found - documents_.begin());
}

void Documents::Open(Document document)
{
    if (const size_t index = Find(document.path); index != kNone) {
        Document& present  = documents_[index];
        present.filesystem = document.filesystem;
        present.editable   = document.editable;
        present.title      = std::move(document.title);
        present.problem    = std::move(document.problem);
        present.preview    = present.preview && document.preview;
        if (!document.project.empty()) {
            present.project = std::move(document.project);
        }
        Activate(index);
        return;
    }
    const bool hasPreview = !documents_.empty() && documents_.back().preview;
    if (document.preview && hasPreview) {
        documents_.back() = std::move(document);
        Activate(documents_.size() - 1);
        return;
    }
    const size_t kept  = documents_.size() - (hasPreview ? 1 : 0);
    const size_t index = document.preview || active_ == kNone ? kept : std::min(active_ + 1, kept);
    documents_.insert(documents_.begin() + static_cast<std::ptrdiff_t>(index), std::move(document));
    Activate(index);
}

void Documents::Activate(size_t index, bool use)
{
    active_ = index;
    if (use) {
        documents_[index].used = ++clock_;
    }
}

void Documents::Close(size_t index)
{
    documents_.erase(documents_.begin() + static_cast<std::ptrdiff_t>(index));
    if (active_ == index) {
        const std::vector<size_t> order = ByUse();
        active_ = order.empty() ? kNone : order.front();
    } else if (active_ != kNone && active_ > index) {
        --active_;
    }
}

void Documents::CloseOthers(size_t index)
{
    Document rest = std::move(documents_[index]);
    documents_.clear();
    documents_.push_back(std::move(rest));
    active_ = 0;
}

void Documents::Clear()
{
    documents_.clear();
    active_ = kNone;
}

void Documents::Restore(std::vector<Document> documents)
{
    documents_ = std::move(documents);
    std::ranges::stable_partition(documents_, std::logical_not(), &Document::preview);
    for (size_t i = 0; i + 1 < documents_.size(); ++i) {
        documents_[i].preview = false;
    }
    const std::vector<size_t> order = ByUse();
    active_ = order.empty() ? kNone : order.front();
    clock_  = order.empty() ? 0 : documents_[active_].used;
}

void Documents::Move(size_t from, size_t to)
{
    const auto at = [this](size_t index) { return documents_.begin() + static_cast<std::ptrdiff_t>(index); };
    if (from < to) {
        std::rotate(at(from), at(from + 1), at(to + 1));
    } else {
        std::rotate(at(to), at(from), at(from + 1));
    }
    if (active_ == from) {
        active_ = to;
    } else if (active_ != kNone && from < active_ && active_ <= to) {
        --active_;
    } else if (active_ != kNone && to <= active_ && active_ < from) {
        ++active_;
    }
}

std::vector<size_t> Documents::ByUse() const
{
    std::vector<size_t> order(documents_.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::ranges::sort(order, std::ranges::greater(), [this](size_t index) { return documents_[index].used; });
    return order;
}
