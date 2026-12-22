#include <rac/net/consent.h>
#include "check.h"

int main() {
    using rac::PlayerId;
    using rac::net::Consent;
    using R = Consent::Result;
    const PlayerId a{0}, b{1}, c{3};
    Consent v;
    CHECK(!v.propose(1, 0, 10, c, 3));
    CHECK(!v.propose(1, 0, 10, PlayerId{32}, 3));
    CHECK(v.propose(1, 0, 10, b, 11));
    CHECK(!v.propose(2, 0, 10, a, 11));
    CHECK(!v.answer(2, c, true));
    CHECK(!v.answer(1, PlayerId{2}, false));
    CHECK(v.answer(1, c, true) && v.answer(1, c, true));
    CHECK(v.advance(2, 11) == R::waiting);
    CHECK(v.answer(1, a, true));
    CHECK(v.advance(3, 11) == R::unanimous);
    CHECK(v.advance(4, 11) == R::idle);
    CHECK(v.propose(2, 4, 10, a, 3));
    CHECK(!v.answer(1, b, true));
    CHECK(v.answer(2, b, true) && v.answer(2, a, false));
    CHECK(v.advance(5, 3) == R::declined);
    CHECK(v.propose(3, 6, 10, a, 3));
    CHECK(v.advance(7, 1) == R::changed);
    CHECK(v.propose(4, 8, 10, a, 3));
    CHECK(v.advance(9, 11) == R::changed);
    CHECK(v.propose(5, UINT32_MAX - 1, 4, a, 3));
    CHECK(v.advance(1, 3) == R::waiting);
    CHECK(v.advance(2, 3) == R::expired);
    CHECK(v.propose(6, 3, 10, a, 1));
    CHECK(v.advance(3, 1) == R::unanimous);
}
