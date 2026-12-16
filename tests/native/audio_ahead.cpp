#include "audio_ahead.h"
#include <cassert>

int main() {
    gflvn::AudioAhead ahead;
    using Bytes = gflvn::AudioAhead::Bytes;
    Bytes output{9};
    assert(ahead.idle());
    ahead.start("a", [] { return Bytes{1,2,3}; });
    assert(!ahead.idle());
    ahead.start("b", [] { return Bytes{4}; });
    assert(!ahead.take("b", output) && output == Bytes{9});
    assert(ahead.take("a", output) && (output == Bytes{1,2,3}));
    assert(ahead.idle() && !ahead.take("a", output));
    ahead.start("bad", []() -> Bytes { throw 1; });
    assert(!ahead.take("bad", output) && output.empty());
    ahead.start("discard", [] { return Bytes{5}; });
    ahead.reset();
    assert(ahead.idle() && !ahead.take("discard", output));
    ahead.start("next", [] { return Bytes{6}; });
    assert(ahead.take("next", output) && output == Bytes{6});
}
