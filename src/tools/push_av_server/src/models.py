"""
Data models for the Push AV Server.
"""

from enum import StrEnum

from pydantic import BaseModel


class SupportedIngestInterface(StrEnum):
    """Supported ingest interfaces for media streams."""
    cmaf = "cmaf-ingest"  # Interface 1
    dash = "dash"  # Interface 2, DASH version
    hls = "hls"  # Interface 2, HLS version


class TrackState(StrEnum):
    """State of a track in the upload process."""
    NOT_STARTED = "not_started"
    INITIAL_PLAYLIST_UPLOADED = "initial_playlist_uploaded"  # HLS only
    INIT_UPLOADED = "init_uploaded"
    SEGMENTS_UPLOADING = "segments_uploading"
    COMPLETED = "completed"


class Track(BaseModel):
    """Represents a track within a session with upload state tracking."""
    name: str
    state: TrackState = TrackState.NOT_STARTED
    segment_count: int = 0


class UploadError(BaseModel):
    """Represents an upload error with associated metadata."""
    session_id: int | None
    file_path: str
    reasons: list[str]


class ValidUpload(BaseModel):
    """Represents a valid upload with associated metadata."""
    session_id: int | None
    file_path: str


class Session(BaseModel):
    """Represents a streaming session with upload tracking."""
    # The session number. DASH and HLS sessions are numbered by their position in the stream's list.
    # cmaf-ingest sessions take the number from the upload path, so a skipped session leaves a gap.
    id: int
    uploaded_segments: list[tuple[str, str]] = []
    uploaded_manifests: list[tuple[str, str]] = []
    complete: bool = False
    # Track state management
    tracks: dict[str, Track] = {}
    # HLS-specific tracking attributes
    hls_expected_track_count: int | None = None
    hls_completed_tracks: int = 0


class Stream(BaseModel):
    """Represents a Push AV stream with configuration and tracking."""
    # Configuration of the PushAv stream
    id: int
    strict_mode: bool = True
    interface: SupportedIngestInterface
    expected_track_names: list[str] | None = None
    # Keep track of the various sessions encountered
    sessions: list[Session] = []
    # tracking uploads with unique file paths
    error_uploads: list[UploadError] = []
    valid_uploads: list[ValidUpload] = []

    def new_session(self, session_id: int | None = None) -> Session:
        """Create a new session for this stream, numbered after the existing sessions unless session_id is given."""
        if session_id is None:
            session_id = len(self.sessions) + 1
        session = Session(id=session_id)
        self.sessions.append(session)
        return session

    def last_in_progress_session(self) -> Session | None:
        """Get the last session that is still in progress."""
        if len(self.sessions) == 0:
            return None
        last_session = self.sessions[-1]
        if not last_session.complete:
            return last_session
        return None


class SignClientCertificate(BaseModel):
    """Request model to sign a client certificate."""
    csr: str


class ExpectedTrackNamesRequest(BaseModel):
    """Request model to update expected track names for a stream."""
    expected_track_names: list[str]
