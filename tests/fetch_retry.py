"""Download with retries, for the fetch_*.py scripts."""

import http.client
import time
import urllib.error
import urllib.request

TIMEOUT = 60            # seconds, per socket operation
DELAYS = (2, 4, 8, 16)  # seconds before each retry


def transient(exc):
    if isinstance(exc, urllib.error.HTTPError):
        return exc.code == 429 or exc.code >= 500
    # OSError covers URLError, timeouts and connection errors; HTTPException a
    # truncated response.
    return isinstance(exc, (OSError, http.client.HTTPException))


def download(url):
    """The body at url. Raises at once on a permanent error, or the last
    transient one when the retries run out."""
    for delay in (*DELAYS, None):
        try:
            with urllib.request.urlopen(url, timeout=TIMEOUT) as r:
                return r.read()
        except Exception as exc:
            if delay is None or not transient(exc):
                raise
            print(f"  retry in {delay}s: {exc}", flush=True)
            time.sleep(delay)
