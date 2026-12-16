"""Host checks for Vita compressed texture layout and explicit pack bounds."""
import struct

from tools.packaging import vita_bc


def test_square_swizzle_has_y_in_the_low_bit():
    blocks = b"".join(bytes([i]) * 8 for i in range(4))
    swizzled = vita_bc.swizzle(blocks, 2, 2, 8)
    assert list(swizzled[::8]) == [0, 2, 1, 3]


def test_rectangular_swizzle_advances_by_square_tiles():
    blocks = b"".join(bytes([i]) * 16 for i in range(8))
    assert list(vita_bc.swizzle(blocks, 4, 2, 16)[::16]) == [0, 4, 1, 5, 2, 6, 3, 7]
    assert list(vita_bc.swizzle(blocks, 2, 4, 16)[::16]) == [0, 2, 1, 3, 4, 6, 5, 7]


def test_header_preserves_logical_dimensions_and_rejects_short_bc_data():
    header = vita_bc.make_texture(7, 5, 3, bytes(64))
    assert struct.unpack_from("<4sIII", header) == (b"VBC1", 7, 5, 3)
    try:
        vita_bc.make_texture(7, 5, 3, bytes(63))
    except ValueError:
        pass
    else:
        raise AssertionError("truncated BC3 data accepted")


def test_scene_popularity_counts_repeated_art_once():
    from tools.packaging.popular_bc import scene_art
    frame = {"t": "say", "stage": [{"char": "a", "expr": 2}, {"char": "b"}]}
    assert scene_art([frame, frame, {"t": "bg", "id": "bg_7"}]) == {
        "spr_a_2", "spr_b_0", "bg_7"
    }


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
