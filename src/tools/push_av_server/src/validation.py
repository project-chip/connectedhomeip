"""
Validation service for media uploads.
"""

import logging
import re
import xml.etree.ElementTree

from models import Session, Stream, SupportedIngestInterface, Track, TrackState

log = logging.getLogger(__name__)


class MatterCMAFUploadValidator:
    """Class to validate media uploads according to Matter specifications."""

    def __init__(self):
        # Path regex patterns
        self.dash_manifest_path_regex = re.compile(r"^session_(?P<sessionNumber>\d+)/index$")
        self.hls_multi_variant_path_regex = re.compile(r"^session_(?P<sessionNumber>\d+)/index$")
        self.hls_media_playlist_path_regex = re.compile(r"^session_(?P<sessionNumber>\d+)/(?P<trackName>[^/]+)/index$")
        self.segment_path_regex = re.compile(
            r"^session_(?P<sessionNumber>\d+)/(?P<trackName>[^/]+)/segment_(?P<segmentNumber>\d+)$")
        self.init_path_regex = re.compile(r"^session_(?P<sessionNumber>\d+)/(?P<trackName>[^/]+)/(?P<initName>[^/]+)$")

    def validate_upload(
        self,
        stream: Stream,
        session: Session | None,
        file_path: str,
        ext: str,
        body: bytes,
        headers: dict
    ) -> tuple[list[str], Session | None]:
        """
        Validate a media upload.
        Returns a tuple of (errors, session).
        """
        errors = []

        if ext in ("mpd", "m3u8") and stream.interface == SupportedIngestInterface.cmaf:
            return ["Unsupported manifest object extension"], session

        if ext == "mpd":
            errors, session = self._validate_mpd_upload(stream, session, file_path, body)
        elif ext == "m3u8":
            errors, session = self._validate_m3u8_upload(stream, session, file_path, body)
        elif ext in ("m4s", "init"):
            errors, session = self._validate_segment_upload(stream, session, file_path, ext, headers)
        else:
            errors.append(f"Invalid extension: {ext}, valid extensions are mpd, m3u8, m4s, init")

        return errors, session

    def _validate_mpd_upload(
        self,
        stream: Stream,
        session: Session | None,
        file_path: str,
        body: bytes
    ) -> tuple[list[str], Session | None]:
        """Validate DASH manifest upload."""
        errors = []

        if stream.interface != SupportedIngestInterface.dash:
            errors.append("Unsupported manifest object extension")

        if session is None:
            session = stream.new_session()

        root = xml.etree.ElementTree.fromstring(body)
        mpd_type = root.attrib.get('type')

        if mpd_type == "dynamic" and len(session.uploaded_segments) > 0:
            errors.append("Dynamic MPD cannot be uploaded after segments have been uploaded")

        if mpd_type == "static":
            if len(session.uploaded_segments) == 0:
                errors.append("Static MPD cannot be uploaded before segments have been uploaded")

            # Mark all tracks as completed when static MPD is uploaded
            if not session.complete:
                for _, track in session.tracks.items():
                    track.state = TrackState.COMPLETED
                session.complete = True

        if not self.dash_manifest_path_regex.match(file_path):
            errors.append("DASH manifest must be uploaded as session_X/index.mpd")

        session.uploaded_manifests.append((f"{file_path}.mpd", f"{file_path}.mpd.crt"))
        return errors, session

    def _validate_m3u8_upload(
        self,
        stream: Stream,
        session: Session | None,
        file_path: str,
        body: bytes
    ) -> tuple[list[str], Session | None]:
        """Validate HLS manifest upload."""
        errors = []

        if stream.interface != SupportedIngestInterface.hls:
            errors.append("Unsupported manifest object extension")

        # Parse the m3u8 content
        body_str = body.decode('utf-8', errors='replace')
        lines = body_str.split('\n')

        # Check if this is a multi-variant playlist or a media playlist
        is_multi_variant = self.hls_multi_variant_path_regex.match(file_path)
        is_media_playlist = self.hls_media_playlist_path_regex.match(file_path)

        if is_multi_variant:
            errors, session = self._validate_hls_multi_variant(stream, session, lines)
        elif is_media_playlist:
            errors, session = self._validate_hls_media_playlist(stream, session, file_path, is_media_playlist, lines, body_str)
        else:
            errors.append(
                "HLS manifest must be uploaded as session_X/index.m3u8 (multi-variant) or session_X/track_name/index.m3u8 (media playlist)")

        if session:
            session.uploaded_manifests.append((f"{file_path}.m3u8", f"{file_path}.m3u8.crt"))

        return errors, session

    def _validate_hls_multi_variant(
        self,
        stream: Stream,
        session: Session | None,
        lines: list[str]
    ) -> tuple[list[str], Session | None]:
        """Validate HLS multi-variant playlist."""
        errors = []

        if session is None:
            session = stream.new_session()

        # Multi-variant playlist must be uploaded first
        if len(session.uploaded_segments) > 0:
            errors.append("Multi-variant playlist must be uploaded first, before any tracks")

        # Count tracks by counting EXT-X-MEDIA and EXT-X-STREAM-INF lines
        track_count = 0
        for line in lines:
            if line.startswith('#EXT-X-MEDIA') or line.startswith('#EXT-X-STREAM-INF'):
                track_count += 1

        if track_count == 0:
            errors.append("Multi-variant playlist must contain at least one EXT-X-MEDIA or EXT-X-STREAM-INF tag")

        # Store track count in session for later validation
        if not session.hls_completed_tracks:
            session.hls_expected_track_count = track_count

        return errors, session

    def _validate_hls_media_playlist(
        self,
        stream: Stream,
        session: Session | None,
        file_path: str,
        is_media_playlist: re.Match,
        lines: list[str],
        body_str: str
    ) -> tuple[list[str], Session | None]:
        """Validate HLS media playlist."""
        errors = []

        if session is None:
            errors.append("No active session when uploading media playlist")
            session = stream.new_session()

        # Validate track name
        track_name_in_path = is_media_playlist.group("trackName")

        # Check if track name is in expected_track_names list
        if stream.expected_track_names and track_name_in_path not in stream.expected_track_names:
            errors.append(
                f"Track name '{track_name_in_path}' must be one of the track names defined during transport allocation: "
                f"{stream.expected_track_names}"
            )

        # Check if this is initial or final media playlist
        has_ext_x_playlist_type = any(line.startswith('#EXT-X-PLAYLIST-TYPE') for line in lines)
        has_ext_x_endlist = any(line.startswith('#EXT-X-ENDLIST') for line in lines)
        has_extinf = any(line.startswith('#EXTINF') for line in lines)
        has_segment_lines = any(not line.startswith('#') and line.strip() != '' for line in lines)

        # Check if multi-variant playlist was uploaded first
        if not session.hls_expected_track_count:
            errors.append("Multi-variant playlist must be uploaded before media playlists")

        # Get or create track
        if track_name_in_path not in session.tracks:
            session.tracks[track_name_in_path] = Track(name=track_name_in_path)

        track = session.tracks[track_name_in_path]

        if track.state != TrackState.NOT_STARTED:
            # Final media playlist
            if not has_ext_x_playlist_type:
                errors.append("Final media playlist must contain #EXT-X-PLAYLIST-TYPE:VOD")
            is_vod = any(line.strip() == '#EXT-X-PLAYLIST-TYPE:VOD' for line in lines)
            if not is_vod:
                errors.append("Final media playlist must contain '#EXT-X-PLAYLIST-TYPE:VOD'")
            if not has_extinf:
                errors.append("Final media playlist must contain #EXTINF tags")
            if not has_segment_lines:
                errors.append("Final media playlist must contain segment lines")

            # Validate track state: must have uploaded segments before final playlist
            if track.state == TrackState.NOT_STARTED:
                errors.append(f"Final media playlist uploaded for track '{track_name_in_path}' before any segments were uploaded")
            elif track.state == TrackState.INITIAL_PLAYLIST_UPLOADED:
                errors.append(
                    f"Final media playlist uploaded for track '{track_name_in_path}' before init segment and segments were uploaded")

            # Mark track as completed
            track.state = TrackState.COMPLETED

            # Track completion
            session.hls_completed_tracks += 1

            # Check if all tracks are completed
            if session.hls_completed_tracks == session.hls_expected_track_count:
                session.complete = True
        else:
            # Initial media playlist
            if has_ext_x_playlist_type:
                errors.append("Initial media playlist must NOT contain #EXT-X-PLAYLIST-TYPE")
            if has_ext_x_endlist:
                errors.append("Initial media playlist must NOT contain #EXT-X-ENDLIST")
            if has_extinf:
                errors.append("Initial media playlist must NOT contain #EXTINF tags")
            if has_segment_lines:
                errors.append("Initial media playlist must NOT contain segment lines")

            # Mark track as having uploaded initial playlist
            track.state = TrackState.INITIAL_PLAYLIST_UPLOADED

        return errors, session

    def _select_cmaf_session(
        self,
        stream: Stream,
        session: Session | None,
        file_path: str,
        ext: str
    ) -> tuple[Session | None, str | None, str | None]:
        """Return the session a cmaf-ingest upload belongs to, a rejection error, and a skipped-session error.

        A cmaf-ingest stream has no manifest and no completion signal, so the session comes from the upload path:

        | session_N in the path     | result                                    |
        |---------------------------|-------------------------------------------|
        | current session           | reuse the current session                 |
        | current + 1               | start session N                           |
        | above current + 1         | start session N, report the skipped ones  |
        | below current             | reject                                    |

        The caller must not update any state for a rejected upload. A skipped-session error does not
        reject the upload: the caller validates it in session N and reports the error with the result.
        """
        path_regex = self.segment_path_regex if ext == "m4s" else self.init_path_regex
        match = path_regex.match(file_path)
        if not match:
            return session, "Path does not adhere to Matter's segment path format", None

        session_number = int(match.group("sessionNumber"))
        if session is not None and session_number == session.id:
            return session, None, None

        next_session_id = 1 if session is None else session.id + 1
        if session_number == next_session_id:
            return stream.new_session(session_number), None, None
        if session_number > next_session_id:
            return stream.new_session(session_number), None, (
                f"Session number must be sequential and start from 1: "
                f"expected session {next_session_id}, received session {session_number}"
            )

        expected = f"session {next_session_id}" if session is None else f"session {session.id} or {next_session_id}"
        return session, (
            f"Session number must be sequential and start from 1: "
            f"expected {expected}, received session {session_number}"
        ), None

    def _validate_segment_upload(
        self,
        stream: Stream,
        session: Session | None,
        file_path: str,
        ext: str,
        headers: dict
    ) -> tuple[list[str], Session | None]:
        """Validate segment upload (m4s or init)."""
        errors = []
        skipped_session_error = None

        if stream.interface == SupportedIngestInterface.cmaf:
            session, rejection_error, skipped_session_error = self._select_cmaf_session(stream, session, file_path, ext)
            if rejection_error:
                return [rejection_error], session

        if session is not None:
            session.uploaded_segments.append((f"{file_path}.{ext}", f"{file_path}.{ext}.crt"))
        else:
            if stream.interface == SupportedIngestInterface.dash:
                errors.append(f"No active session when uploading {file_path}.{ext}, segment uploaded before mpd")
            elif stream.interface == SupportedIngestInterface.hls:
                errors.append(f"No active session when uploading {file_path}.{ext}, segment uploaded before multi-variant playlist")

        # Validate path format
        path_regex = self.segment_path_regex if ext == "m4s" else self.init_path_regex
        match = path_regex.match(file_path)

        if not match:
            errors.append("Path does not adhere to Matter's segment path format")
        else:
            # Validate track name
            track_name_in_path = match.group("trackName")

            # Check if track name is in expected_track_names list
            if stream.expected_track_names and track_name_in_path not in stream.expected_track_names:
                errors.append(
                    f"Track name '{track_name_in_path}' must be one of the track names defined during transport allocation: "
                    f"{stream.expected_track_names}"
                )

            # Get or create track for state validation
            if session and track_name_in_path not in session.tracks:
                session.tracks[track_name_in_path] = Track(name=track_name_in_path)

            if session:
                track = session.tracks[track_name_in_path]

                # For init files, ensure init file name matches track name
                if ext == "init":
                    init_name = match.group("initName")
                    if init_name != track_name_in_path:
                        errors.append(
                            f"Init file name must match track name: expected '{track_name_in_path}', received '{init_name}'"
                        )

                # Session number must start from 1 and increment
                session_number = int(match.group("sessionNumber"))
                if session_number != session.id:
                    errors.append(
                        f"Session number must be sequential and start from 1: "
                        f"expected session {session.id}, received session {session_number}"
                    )

                # Segment number validation (only for m4s files)
                if ext == "m4s":
                    segment_number = int(match.group("segmentNumber"))
                    if segment_number < 1001:
                        errors.append(
                            f"Segment number must start from 1001: received segment number {segment_number}"
                        )
                    elif segment_number > 9999:
                        errors.append(
                            f"Segment number cannot exceed 9999: received segment number {segment_number}"
                        )
                    else:
                        # Check if segment number is properly incremented
                        # Expected segment number based on track's segment count
                        expected_segment_number = 1001 + track.segment_count
                        if segment_number != expected_segment_number:
                            errors.append(
                                f"Segment number must increment by 1 starting from 1001: "
                                f"expected segment {expected_segment_number}, received segment {segment_number}"
                            )

                # Validate upload order based on interface type
                if stream.interface in (SupportedIngestInterface.dash, SupportedIngestInterface.cmaf):
                    if ext == "init":
                        # For DASH and CMAF ingest, init must be uploaded first for the track
                        if track.state not in (TrackState.NOT_STARTED, TrackState.INIT_UPLOADED):
                            errors.append(f"Init segment for track '{track_name_in_path}' must be uploaded before any segments")
                        elif track.state == TrackState.INIT_UPLOADED:
                            errors.append(
                                f"Init segment for track '{track_name_in_path}' already uploaded, duplicate upload not allowed")
                        elif stream.interface == SupportedIngestInterface.dash or not errors:
                            # CMAF ingest only records the init when this upload has no error
                            track.state = TrackState.INIT_UPLOADED
                    elif ext == "m4s":
                        # For DASH and CMAF ingest, m4s segments must be uploaded after init
                        if track.state == TrackState.NOT_STARTED:
                            errors.append(f"Media segment for track '{track_name_in_path}' uploaded before init segment")

                elif stream.interface == SupportedIngestInterface.hls:
                    if ext == "init":
                        # For HLS, init must be uploaded after initial media playlist
                        if track.state == TrackState.NOT_STARTED:
                            errors.append(f"Init segment for track '{track_name_in_path}' uploaded before initial media playlist")
                        elif track.state == TrackState.INIT_UPLOADED:
                            errors.append(
                                f"Init segment for track '{track_name_in_path}' already uploaded, duplicate upload not allowed")
                        elif track.state == TrackState.SEGMENTS_UPLOADING:
                            errors.append(f"Init segment for track '{track_name_in_path}' uploaded after segments started")
                        elif track.state == TrackState.COMPLETED:
                            errors.append(f"Init segment for track '{track_name_in_path}' uploaded after track was completed")
                        else:
                            track.state = TrackState.INIT_UPLOADED
                    elif ext == "m4s":
                        # For HLS, m4s segments must be uploaded after initial playlist and init
                        if track.state == TrackState.NOT_STARTED:
                            errors.append(f"Media segment for track '{track_name_in_path}' uploaded before initial media playlist")
                        elif track.state == TrackState.INITIAL_PLAYLIST_UPLOADED:
                            errors.append(f"Media segment for track '{track_name_in_path}' uploaded before init segment")
                        elif track.state == TrackState.COMPLETED:
                            errors.append(f"Media segment for track '{track_name_in_path}' uploaded after track was completed")

                # Count every m4s upload, including rejected ones, so the next expected segment number follows it.
                if ext == "m4s":
                    track.segment_count += 1
                    # CMAF ingest only moves on to segments once the init was accepted
                    if stream.interface != SupportedIngestInterface.cmaf or track.state in (
                            TrackState.INIT_UPLOADED, TrackState.SEGMENTS_UPLOADING):
                        track.state = TrackState.SEGMENTS_UPLOADING

            # HLS-specific validation for media segments
            if stream.interface == SupportedIngestInterface.hls and ext == "m4s":
                extinf_duration = headers.get('X-EXTINF-duration')
                if extinf_duration is None:
                    errors.append("HLS media segments must include X-EXTINF-duration header")
                else:
                    try:
                        float(extinf_duration)
                    except ValueError:
                        errors.append(
                            f"X-EXTINF-duration header must be a valid decimal floating-point value, received: {extinf_duration}")

        if skipped_session_error:
            errors.insert(0, skipped_session_error)

        return errors, session
