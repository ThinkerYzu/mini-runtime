# MCP service

`python3 tools/view.py --mcp [URL]` serves the [Model Context Protocol](https://modelcontextprotocol.io/) at `/mcp` on the viewer's loopback origin. An MCP client (an AI agent, or a script) can open a page in the runtime, inspect it with injected JavaScript, click, type, scroll and navigate, while a person watches and uses the same page through the ordinary viewer URL. Commands below run from the repository root.

## Install and launch

The endpoint uses the official MCP Python SDK and an ASGI server. They are optional: ordinary `tools/view.py URL` runs need neither. Install the exact tested releases into a virtual environment (Python 3.11 or later; tested with 3.14.4):

```sh
python3 -m venv ~/.local/share/mini-runtime/mcp-venv
~/.local/share/mini-runtime/mcp-venv/bin/pip install -r tools/requirements-mcp.txt
```

Then start the launcher with that environment's Python:

```sh
~/.local/share/mini-runtime/mcp-venv/bin/python tools/view.py --mcp
~/.local/share/mini-runtime/mcp-venv/bin/python tools/view.py --mcp https://en.wikipedia.org/wiki/Main_Page
```

Without a URL the service starts with no page; with one, it opens that page as usual. The launcher prints the viewer URL and a line such as:

```
MCP http://127.0.0.1:41235/mcp token file /home/me/.cache/mini-runtime/sessions/viewer-x1y2/mcp-token
```

The service runs until Ctrl+C; closing a page keeps the endpoint, the viewer URL and the profile lock. Pick a fixed port with `--port 8765` when a client configuration should keep working across restarts (the token changes on every launch). Run with a Python that lacks the packages, and `--mcp` stops with the install commands above.

## Connect a client

The endpoint speaks MCP's Streamable HTTP transport. Authenticate every request with `Authorization: Bearer TOKEN`, where `TOKEN` is the contents of the printed token file (mode 600). This token is separate from the viewer URL's token: page evaluation is a stronger capability than viewing, and the viewer token is refused at `/mcp` (as a bearer token, and in any query string).

A client configuration that takes a URL and headers looks like:

```json
{
  "mcpServers": {
    "mini-runtime": {
      "type": "http",
      "url": "http://127.0.0.1:8765/mcp",
      "headers": {"Authorization": "Bearer PASTE-THE-TOKEN-FILE-CONTENTS"}
    }
  }
}
```

With Claude Code, for example: `claude mcp add --transport http mini-runtime http://127.0.0.1:8765/mcp --header "Authorization: Bearer $(cat TOKEN-FILE)"`.

From Python, with the pinned SDK:

```python
import asyncio, httpx2
from mcp import Client
from mcp.client.streamable_http import streamable_http_client

async def main(token):
    http = httpx2.AsyncClient(headers={"Authorization": "Bearer " + token})
    async with Client(streamable_http_client("http://127.0.0.1:8765/mcp", http_client=http)) as client:
        opened = (await client.call_tool("runtime.open", {"url": "https://example.com/", "operation_id": "open-1"})).structured_content
        doc = opened["frames"][0]["document_id"]
        links = await client.call_tool("page.evaluate", {
            "runtime_id": opened["runtime_id"], "document_id": doc, "operation_id": "links-1",
            "script": "({selector}) => Array.from(document.querySelectorAll(selector), a => ({text: a.textContent, href: a.href}))",
            "args": {"selector": "a"}})
        print(links.structured_content["result"]["value"])

asyncio.run(main(open("TOKEN-FILE").read().strip()))
```

### Protocol versions

| Client | Protocol | Tested |
|---|---|---|
| MCP Python SDK 2.3.0, default mode | 2026-07-28 (single requests, no session; JSON answers, an event stream once a call takes longer than 15 s) | yes |
| MCP Python SDK 2.3.0, `mode="legacy"` | 2025-11-25 (initialize handshake, `Mcp-Session-Id`, event-stream answers) | yes |
| MCP Python SDK 1.30.0 (`ClientSession`) | 2025-11-25 | yes |

Older handshake versions (2024-11-05 to 2025-06-18) are whatever the pinned SDK negotiates; they are not tested here. An unknown version is refused by the SDK. A protocol session is only a transport detail: ending it (or a client disconnecting) never opens, closes or takes over a page.

## Tools

Every page tool takes `runtime_id`, `frame_id` (default `main`) and the frame's current `document_id`, from `runtime.open`, `page.info` or the previous result. A document replaced by a navigation fails later calls with `stale_document`; an operation it interrupts ends with `document_changed`. Mutating tools take a caller-chosen `operation_id`: repeating it with the same arguments returns the same operation and outcome instead of running it again, and different arguments fail with `operation_conflict`. Arguments are checked against each tool's input schema before anything runs (`invalid_request`).

| Tool | What it does |
|---|---|
| `runtime.list` | The open runtime (none or one): id, state, URL, PID, whether a viewer tab is attached; what became of the previous one |
| `runtime.open` | Open an http(s) URL into the empty slot (`runtime_exists` otherwise); returns once the document is parsed and DOMContentLoaded ran, with its ids and the `viewer_url` a person can open |
| `runtime.close` | Close the page and its frames; the endpoint and viewer URL stay |
| `page.info` | URL, state, viewport, viewer state; each frame's id, document id, and last-read URL, title and Back/Forward availability |
| `page.evaluate` | Call a JavaScript function expression as `fn(args, context)` in the page and await its Promise ([details](viewer.md#runtime-control)) |
| `page.click`, `page.type`, `page.key`, `page.scroll`, `page.navigate` | Basic input through the runtime's own event and default-action path, with or without a viewer tab ([details](viewer.md#runtime-control)) |
| `operation.status` | An operation's state and kept outcome; `unknown` after eviction (32 outcomes, 5 minutes) |
| `operation.cancel` | A queued operation never runs; a started one is asked to stop, and is not undone |

### Results and errors

A successful call returns the outcome as `structuredContent`, with the same JSON as text. For page operations it is:

```json
{"operation_id": "links-1", "runtime_id": "r-…", "frame_id": "main", "document_id": "d-…", "sequence": [7], "state": "done",
 "result": {"kind": "value", "value": [{"text": "More information...", "href": "https://www.iana.org/domains/example"}]}}
```

`result` is `{"kind": "undefined"}` when the function returned nothing. A failure is a tool result with `isError: true` and

```json
{"error": {"code": "script_error", "message": "Error: boom", "phase": "execution", "execution_state": "started"},
 "operation_id": "…", "runtime_id": "…", "frame_id": "main", "document_id": "…", "state": "failed"}
```

`execution_state` says whether any of the operation ran: `not_started`, `started` (it may have changed the page), `unknown`, or `runtime_terminated` (the runtime was killed; its page state is gone). Codes include `invalid_request`, `operation_conflict`, `runtime_not_found`, `runtime_exists`, `frame_not_found`, `stale_document`, `document_changed`, `target_not_found`, `ambiguous_target`, `target_not_visible`, `target_obscured`, `unsupported_value`, `result_too_large`, `script_error`, `stale_node`, `deadline_exceeded`, `cancelled`, `queue_full`, `navigation_failed`, `navigation_refused`, `no_history_entry`, `runtime_exited` and `execution_unknown`. Wrong credentials, hosts and malformed protocol messages are HTTP or protocol errors, not tool results.

### Cancellation and lost replies

A call whose request goes away cancels its own operation, and only that one: a 2026-07-28 client closing the response stream, or a 2025-11-25 client's `notifications/cancelled`. A cancelled operation that had started is asked to stop in the page (its cleanup handlers run); it is not rolled back. A runtime that cannot answer within a second is killed, as described in [cancellation and runaway scripts](viewer.md#runtime-control). `runtime.open` and `runtime.close` are not cancelled by a lost request; they finish.

A lost reply is not evidence that nothing happened. Ask `operation.status` with the same `operation_id`; do not retry a mutating operation whose status is `unknown`.

## Limits and access

| Bound | Value |
|---|---|
| Request body | 1 MiB (413 above it) |
| Script source | 128 KiB; arguments 256 KiB encoded |
| Result value | 1 MiB, depth 64; a whole result over 3 MiB keeps the value in `structuredContent` only |
| Pending operations | 64 (4 MiB of sources), 8 awaiting Promises |
| Deadline | 1 to 60,000 ms from admission, default 10,000 |
| Legacy protocol sessions | 16 at once, ended after 10 idle minutes |

The endpoint listens on IPv4 loopback with the viewer. It requires the listener's own `Host`, an `Origin` (when sent) equal to the viewer's origin, no query string, and the bearer token; these are checked before the SDK reads the request. Not supported: remote hosting, OAuth, stdio transport, more than one top-level page per service, screenshots, `page.diagnostics` (designed, not built yet), isolated script worlds and scripts that run on every new document.

The service writes one line per call to `mcp.log` in the session directory: time, tool, operation id, outcome code, duration and sizes. Tokens, scripts, arguments, results and page content are not logged. Values an authenticated client asks for can contain page data; keep client transcripts as private as the profile.

## How it is hosted

`--mcp` serves the viewer on its ASGI frontend (`bench/viewer_asgi.py`, uvicorn on a thread of the driver process) instead of the standard-library one. Both frontends answer the same routes through the same code in `bench/http_viewer.py`, so pages, `/api/*`, the WebSocket, `/media` streams and the access policy behave the same. The MCP adapter (`bench/mcp_service.py`) maps tools onto runtime control (`bench/runtime_control.py`); no MCP code runs in the runtime. Run the checks with the environment's Python:

```sh
~/.local/share/mini-runtime/mcp-venv/bin/python bench/test_mcp_service.py
VIEWER_FRONTEND=asgi ~/.local/share/mini-runtime/mcp-venv/bin/python bench/test_http_viewer.py
```
