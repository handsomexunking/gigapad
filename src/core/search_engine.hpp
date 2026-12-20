#pragma once
#include "document.hpp"

namespace gp {
struct Match {
    Offset begin, end;
    bool operator==(const Match&) const = default;
};

struct Query {
    std::wstring text;
    bool matchCase=false, regex=false;
};

// Construct and destroy on the document owner thread. A document retires
// active searches before any edit or remap. Old results belong to the old text.
class Search {
    friend class Document;
    const Document* owner_;
    Offset matchedBytes_=0; // read only after join
    void join();
    struct Results;
    std::unique_ptr<Results> results_;
    std::atomic<Offset> scanned_{0}, count_{0};
    std::atomic<bool> done_{false}, failed_{false};
    std::exception_ptr error_;
    std::jthread worker_;
    void scan(const Document&, const Query&, std::stop_token);
public:
    explicit Search(const Document&,Query);
    ~Search();
    void cancel() { worker_.request_stop(); }
    void wait();
    bool done() const { return done_.load(); }
    bool failed() const { return failed_.load(); }
    Offset scanned() const { return scanned_.load(); }
    Offset count() const { return count_.load(); }
    Match at(Offset index) const;
};
}
