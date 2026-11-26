from __future__ import annotations

import os
import sys
from pathlib import Path
from unittest.mock import patch

GUI_DIR = Path(__file__).resolve().parent.parent
if str(GUI_DIR) not in sys.path:
    sys.path.insert(0, str(GUI_DIR))

import pytest
from versioning import (
    DEFAULT_BASE_VERSION,
    Version,
    determine_release,
    find_highest_version,
    get_app_version,
)


def test_version_parse() -> None:
    v1 = Version.parse("2.0")
    assert v1 is not None
    assert v1.major == 2
    assert v1.minor == 0
    assert v1.patch is None
    assert v1.string == "2.0"
    assert v1.tag == "v2.0"

    v2 = Version.parse("v2.1")
    assert v2 is not None
    assert v2.major == 2
    assert v2.minor == 1
    assert v2.patch is None
    assert v2.string == "2.1"
    assert v2.tag == "v2.1"

    v3 = Version.parse("v2.0.1")
    assert v3 is not None
    assert v3.major == 2
    assert v3.minor == 0
    assert v3.patch == 1
    assert v3.string == "2.0.1"
    assert v3.tag == "v2.0.1"

    v4 = Version.parse("v2.0.0-build.2")
    assert v4 is not None
    assert v4.major == 2
    assert v4.minor == 0
    assert v4.patch == 0

    assert Version.parse("invalid") is None
    assert Version.parse("") is None


def test_version_bumps() -> None:
    v = Version(2, 0)
    assert v.bump_minor().string == "2.1"
    assert v.bump_minor().tag == "v2.1"

    v9 = Version(2, 9)
    assert v9.bump_minor().string == "2.10"
    assert v9.bump_minor().tag == "v2.10"

    assert v.bump_major().string == "3.0"
    assert v.bump_major().tag == "v3.0"

    assert v.bump_patch().string == "2.0.1"
    assert v.bump_patch().bump_patch().string == "2.0.2"


def test_find_highest_version() -> None:
    tags = ["v2.0", "2.0", "non-version-tag", "v2.1", "v2.0.5"]
    highest = find_highest_version(tags)
    assert highest is not None
    assert highest.string == "2.1"

    tags2 = ["v2.0", "v2.9", "v2.10", "v2.3"]
    highest2 = find_highest_version(tags2)
    assert highest2 is not None
    assert highest2.string == "2.10"

    # With build suffix tags
    tags3 = ["v2.0.0-build.1", "v2.0.0-build.2"]
    highest3 = find_highest_version(tags3)
    assert highest3 is not None
    assert highest3.major == 2
    assert highest3.minor == 0

    assert find_highest_version([]) is None
    assert find_highest_version(["invalid", "random-tag"]) is None


def test_determine_release_default_bump() -> None:
    decision = determine_release(
        commit_message="feat: regular feature merge",
        tags=["v0.1", "v2.0.0-build.2"],
        head_tags=[],
    )
    assert not decision.skip
    assert decision.version == "0.2"
    assert decision.tag == "v0.2"


def test_determine_release_from_build_tags() -> None:
    decision = determine_release(
        commit_message="feat: regular feature merge",
        tags=["v2.0.0-build.1", "v2.0.0-build.2"],
        head_tags=[],
    )
    assert not decision.skip
    assert decision.version == "0.1"
    assert decision.tag == "v0.1"


def test_determine_release_no_existing_tags() -> None:
    decision = determine_release(
        commit_message="Initial commit",
        tags=[],
        head_tags=[],
    )
    assert not decision.skip
    assert decision.version == "0.1"
    assert decision.tag == "v0.1"


def test_determine_release_commit_directive_version() -> None:
    decision = determine_release(
        commit_message="feat: big milestone [version: 3.0]",
        tags=["v2.0", "v2.1"],
        head_tags=[],
    )
    assert not decision.skip
    assert decision.version == "3.0"
    assert decision.tag == "v3.0"

    decision2 = determine_release(
        commit_message="feat: explicit release [release: 2.5]",
        tags=["v2.0"],
        head_tags=[],
    )
    assert not decision2.skip
    assert decision2.version == "2.5"
    assert decision2.tag == "v2.5"


def test_determine_release_commit_directive_bumps() -> None:
    decision_major = determine_release(
        commit_message="feat: next-gen [bump: major]",
        tags=["v0.1"],
        head_tags=[],
    )
    assert decision_major.version == "1.0"
    assert decision_major.tag == "v1.0"

    decision_patch = determine_release(
        commit_message="fix: hotfix [bump: patch]",
        tags=["v0.1"],
        head_tags=[],
    )
    assert decision_patch.version == "0.1.1"
    assert decision_patch.tag == "v0.1.1"


def test_determine_release_skip_directives() -> None:
    for msg in ["[skip release]", "[skip-release]", "[skip_release]", "[no release]", "[no-release]"]:
        decision = determine_release(
            commit_message=f"docs: update readme {msg}",
            tags=["v2.0"],
            head_tags=[],
        )
        assert decision.skip is True


def test_determine_release_head_tagged() -> None:
    decision = determine_release(
        commit_message="chore: release commit",
        tags=["v2.0", "v2.1"],
        head_tags=["v2.1"],
    )
    assert not decision.skip
    assert decision.version == "2.1"
    assert decision.tag == "v2.1"


def test_determine_release_manual_override() -> None:
    decision = determine_release(
        manual_override="3.5",
        commit_message="feat: manual trigger",
        tags=["v2.0"],
        head_tags=[],
    )
    assert not decision.skip
    assert decision.version == "3.5"
    assert decision.tag == "v3.5"


def test_get_app_version_from_env() -> None:
    with patch.dict(os.environ, {"IRFFB_VERSION": "2.4"}):
        assert get_app_version() == "2.4"

    with patch.dict(os.environ, {"IRFFB_VERSION": "v2.4"}):
        assert get_app_version() == "2.4"


def test_get_app_version_from_file(tmp_path: Path) -> None:
    with patch.dict(os.environ, {}, clear=True):
        os.environ.pop("IRFFB_VERSION", None)
        v = get_app_version()
        assert v != ""
