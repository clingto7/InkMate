"""6-digit pairing session store for desktop <-> Android single-screen handoff."""

from __future__ import annotations

import json
import secrets
from datetime import datetime, timedelta, timezone
from pathlib import Path

from .schemas import SessionSnapshot


def utc_now_iso() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


class SessionStore:
    """In-memory + optional JSON-backed store for 6-digit paired handoff sessions."""

    def __init__(self, data_dir: Path | None = None, ttl_hours: int = 12) -> None:
        self._data_dir = data_dir
        self._ttl = timedelta(hours=ttl_hours)
        self._sessions: dict[str, SessionSnapshot] = {}
        self._load_persisted()

    def _session_path(self, pair_code: str) -> Path | None:
        if self._data_dir is None:
            return None
        return self._data_dir / "sessions" / f"{pair_code}.json"

    def _load_persisted(self) -> None:
        if self._data_dir is None:
            return
        root = self._data_dir / "sessions"
        if not root.is_dir():
            return
        for path in sorted(root.glob("*.json")):
            try:
                snap = SessionSnapshot.model_validate_json(path.read_text(encoding="utf-8"))
                self._sessions[snap.pairCode] = snap
            except (OSError, ValueError):
                continue

    def _save(self, snapshot: SessionSnapshot) -> None:
        self._sessions[snapshot.pairCode] = snapshot
        path = self._session_path(snapshot.pairCode)
        if path is not None:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(snapshot.model_dump_json(indent=2), encoding="utf-8")

    def _generate_code(self) -> str:
        for _ in range(32):
            code = f"{secrets.randbelow(1_000_000):06d}"
            if code not in self._sessions:
                return code
        raise RuntimeError("Unable to allocate unique 6-digit pairing code")

    def create(self, initial: SessionSnapshot) -> SessionSnapshot:
        pair_code = self._generate_code()
        expires_at = (datetime.now(timezone.utc) + self._ttl).strftime("%Y-%m-%dT%H:%M:%SZ")
        created = initial.model_copy(
            update={
                "pairCode": pair_code,
                "revision": 1,
                "expiresAt": expires_at,
            }
        )
        self._save(created)
        return created

    def get(self, pair_code: str) -> SessionSnapshot | None:
        snap = self._sessions.get(pair_code.strip())
        if snap is None:
            return None
        try:
            exp = datetime.fromisoformat(snap.expiresAt.replace("Z", "+00:00"))
            if datetime.now(timezone.utc) > exp:
                return None
        except ValueError:
            pass
        return snap

    def save(self, snapshot: SessionSnapshot) -> SessionSnapshot:
        self._save(snapshot)
        return snapshot
