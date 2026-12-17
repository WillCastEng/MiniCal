"""Authorize MiniCal once and send the grant only to the selected USB port."""

import argparse
import json
import sys
from pathlib import Path

import serial
from google_auth_oauthlib.flow import InstalledAppFlow
from serial.tools.list_ports import comports

SCOPE = "https://www.googleapis.com/auth/calendar.readonly"
TIMEZONES = {
    "pacific": "PST8PDT,M3.2.0,M11.1.0",
    "mountain": "MST7MDT,M3.2.0,M11.1.0",
    "arizona": "MST7",
    "central": "CST6CDT,M3.2.0,M11.1.0",
    "eastern": "EST5EDT,M3.2.0,M11.1.0",
    "alaska": "AKST9AKDT,M3.2.0,M11.1.0",
    "hawaii": "HST10",
    "utc": "UTC0",
}


def authorize(client, port, timezone):
    config = json.loads(client.read_text(encoding="utf-8-sig"))
    desktop = config["installed"]
    if desktop["auth_uri"] not in {
        "https://accounts.google.com/o/oauth2/auth",
        "https://accounts.google.com/o/oauth2/v2/auth",
    } or desktop["token_uri"] != "https://oauth2.googleapis.com/token":
        raise ValueError("Expected a Google Desktop app client")

    # Check the port before opening the browser and hold it until provisioning.
    with serial.Serial(port, 115200, timeout=.3, write_timeout=4) as board:
        flow = InstalledAppFlow.from_client_config(config, [SCOPE], autogenerate_code_verifier=True)
        print("Complete the read-only Google Calendar approval in your browser.", flush=True)
        grant = flow.run_local_server(
            host="127.0.0.1", port=0, timeout_seconds=180, prompt="consent",
            authorization_prompt_message=None, success_message="MiniCal received your approval.",
        )
        if not grant.refresh_token or (grant.granted_scopes and SCOPE not in grant.granted_scopes):
            raise ValueError("Google did not provide the requested read-only access")
        packet = json.dumps(
            {"id": desktop["client_id"], "secret": desktop["client_secret"],
             "refresh": grant.refresh_token, "tz": timezone}, separators=(",", ":"),
        )
        if len(packet) > 2048:
            raise ValueError("Grant exceeds firmware capacity")
        board.reset_input_buffer()
        board.write(("google-grant " + packet + "\n").encode("ascii"))
        from time import monotonic
        deadline = monotonic() + 12
        while monotonic() < deadline:
            reply = board.readline().strip()
            if reply == b"Google authorization stored.":
                print("MiniCal saved the authorization. You can unplug the computer after it syncs.")
                return
            if reply == b"Google authorization rejected.":
                break
        raise RuntimeError("MiniCal did not confirm storage")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list-ports", action="store_true")
    parser.add_argument("--client", type=Path)
    parser.add_argument("--port")
    parser.add_argument("--timezone", choices=TIMEZONES, default="pacific")
    args = parser.parse_args()
    if args.list_ports:
        for device in comports():
            print(f"{device.device}  {device.description}")
        return
    if not args.client or not args.port:
        parser.error("--client and --port are required for authorization")
    authorize(args.client, args.port, TIMEZONES[args.timezone])


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"MiniCal setup did not complete ({type(error).__name__}). "
              "Check the Desktop client JSON, USB port, and Google consent.", file=sys.stderr)
        raise SystemExit(1)
