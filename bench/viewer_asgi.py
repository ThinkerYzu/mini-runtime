"""The viewer service's ASGI frontend (DESIGN "Standalone viewer HTTP MCP service", hosting).

The same routes, access policy, API ops, /media streams and WebSocket calls as http_viewer.Service,
which keeps serving ordinary runs on the standard library; both use http_viewer.BaseService, so the
viewer's semantics live in one place. What this frontend adds is a host for an ASGI application on
the same loopback origin: the MCP endpoint (mcp_service.Endpoint) at /mcp, with one lifespan and
one process. It needs the optional packages in tools/requirements-mcp.txt (uvicorn, websockets).

uvicorn serves it on its own thread and event loop, so the driver's main thread runs runtimes as
before. Everything that can block (an API op, a poll, a /media chunk fetched through the API
process) runs in a bounded worker pool, never on the event loop, so slow resources do not delay
/mcp or the renderer's calls.
"""
import asyncio
from concurrent.futures import ThreadPoolExecutor
from contextlib import AsyncExitStack
import json
import signal
import socket
import threading

import uvicorn

import http_viewer
from http_viewer import Headers, SocketClosed

WORKERS = 64        # threads for the viewer's blocking work (API ops, polls, /media chunks)


class DroppedSocket:
    """A WebSocket as drop_sockets sees it: shutdown() ends its connection without a close frame."""

    def __init__(self, loop, transport):
        self.loop, self.transport = loop, transport

    def shutdown(self, how=None):
        if self.transport is not None:
            self.loop.call_soon_threadsafe(self.transport.abort)


class Service(http_viewer.BaseService):
    """The viewer's loopback listener as an ASGI application served by uvicorn. `mcp`, when set
    before start(), is an ASGI endpoint for /mcp with a `lifespan()` async context manager."""

    def __init__(self, address, viewer, mcp=None):
        super().__init__(address, viewer)
        self.mcp = mcp
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind((self.host, self.port))
        self.sock.listen(128)
        self.bound(self.sock.getsockname()[1])
        self.pool = ThreadPoolExecutor(WORKERS, thread_name_prefix="viewer")
        self.loop = None
        self.server = None
        self.thread = None

    # ---- lifetime ----

    def start(self, on_signal=None):
        """Listen; in the main thread SIGINT and SIGTERM stop the viewer's runtime, or call
        `on_signal` (runtime control: the whole service stops)."""
        config = uvicorn.Config(self.app, interface="asgi3", http="h11", ws="websockets-sansio", lifespan="on", log_level="warning", access_log=False,
                                ws_max_size=http_viewer.MAX_GL, ws_ping_interval=None, timeout_graceful_shutdown=2,
                                server_header=False, date_header=False)
        self.server = uvicorn.Server(config)
        self.thread = threading.Thread(target=self.server.run, kwargs={"sockets": [self.sock]}, daemon=True, name="viewer-asgi")
        self.thread.start()
        while not self.server.started:
            if not self.thread.is_alive():
                raise RuntimeError("the viewer's ASGI server did not start")
            self.thread.join(0.02)
        if threading.current_thread() is threading.main_thread():
            stop = on_signal or (lambda: self.viewer.stop())
            self.old_sigint = signal.signal(signal.SIGINT, lambda *_: stop())
            self.old_sigterm = signal.signal(signal.SIGTERM, lambda *_: stop())
        return self

    def close(self):
        self.viewer.stop()
        self.drop_sockets()
        if self.server is not None:
            self.server.should_exit = True
            self.thread.join(10)
        self.sock.close()
        self.pool.shutdown(wait=False, cancel_futures=True)
        if self.old_sigint is not None:
            signal.signal(signal.SIGINT, self.old_sigint)
            signal.signal(signal.SIGTERM, self.old_sigterm)

    # ---- ASGI ----

    async def app(self, scope, receive, send):
        kind = scope["type"]
        if kind == "lifespan":
            await self.lifespan(receive, send)
            return
        path = scope.get("raw_path", b"").decode("latin-1").split("?", 1)[0] or scope["path"]
        if self.mcp is not None and (path == "/mcp" or path.startswith("/mcp/")):
            await self.mcp(scope, receive, send)
            return
        if kind == "websocket":
            await self.websocket(path, scope, receive, send)
        elif kind == "http":
            await self.http(path, scope, receive, send)

    async def lifespan(self, receive, send):
        """One lifespan for the viewer and the MCP endpoint (its SDK session manager)"""
        await receive()  # lifespan.startup
        self.loop = asyncio.get_running_loop()
        async with AsyncExitStack() as stack:
            try:
                if self.mcp is not None:
                    await stack.enter_async_context(self.mcp.lifespan())
            except Exception as e:
                await send({"type": "lifespan.startup.failed", "message": repr(e)[:300]})
                return
            await send({"type": "lifespan.startup.complete"})
            await receive()  # lifespan.shutdown
        await send({"type": "lifespan.shutdown.complete"})

    def run(self, fn, *args):
        return asyncio.get_running_loop().run_in_executor(self.pool, fn, *args)

    @staticmethod
    async def respond(send, code, body, headers):
        await send({"type": "http.response.start", "status": code,
                    "headers": [(k.encode(), v.encode()) for k, v in headers]})
        await send({"type": "http.response.body", "body": body})

    async def http(self, path, scope, receive, send):
        headers = Headers((k.decode("latin-1"), v.decode("latin-1")) for k, v in scope["headers"])
        query = scope.get("query_string", b"").decode("latin-1")
        method = scope["method"]
        api = path.startswith("/api/")
        request_size = len(method) + len(scope.get("raw_path") or b"") + 13 + sum(len(k) + len(v) + 4 for k, v in scope["headers"])

        async def reply(code, data, content_type="application/json"):
            body = json.dumps(data).encode() if content_type == "application/json" else data
            out = self.response_headers(path, content_type, len(body))
            await self.respond(send, code, body, out)
            if api:
                self.viewer.stats["http_api_bytes_out"] += len(body) + 17 + sum(len(k) + len(v) + 4 for k, v in out)

        if method == "GET" and path.startswith("/media/"):
            # a media element's own load: no token header, the handle is the capability
            if not self.host_ok(headers):
                await reply(403, {"error": "Unexpected Host"})
                return
            await self.media_route(path[len("/media/"):], headers.get("Range"), receive, send)
            return
        if method == "GET":
            if api:
                self.count_request(request_size)
            if path == "/api/ws":
                # (a plain request to the WebSocket's endpoint)
                refused = None if self.websocket_refused else self.websocket_refusal(headers, query)
                await reply(*(refused or ((404, {"error": "Not found"}) if self.websocket_refused else
                                          (400, {"error": "Expected a WebSocket handshake"}))))
                return
            await reply(*await self.run(self.get, path, query, headers))
            return
        if method == "POST" and not path.startswith("/control/"):
            try:
                length = int(headers.get("Content-Length", "0"))
            except ValueError:
                length = 0
            self.count_request(request_size + max(length, 0))
            body = b""
            if self.refusal(headers, api=True) is None and 0 < length <= (http_viewer.MAX_GL if path == "/api/webgl" else http_viewer.MAX_BODY):
                while len(body) < length:
                    message = await receive()
                    if message["type"] == "http.disconnect":
                        return
                    body += message.get("body", b"")
                    if not message.get("more_body"):
                        break
            await reply(*await self.run(self.post, path, headers, length, lambda n: body[:n]))
            return
        await reply(404 if method in ("GET", "POST") else 405, {"error": "Not found"})

    async def media_route(self, handle, range_header, receive, send):
        """/media/<handle>: BaseService.media's parts, each produced in a worker; a browser that
        goes away closes the stream between chunks."""
        parts = self.media(handle, range_header)
        gone = asyncio.Event()

        async def watch():
            while (await receive())["type"] != "http.disconnect":
                pass
            gone.set()
        watcher = asyncio.ensure_future(watch())
        try:
            code, headers = await self.run(next, parts)
            length = next((int(v) for k, v in headers if k == "Content-Length"), None)
            await send({"type": "http.response.start", "status": code,
                        "headers": [(k.encode(), str(v).encode()) for k, v in headers]})
            sent = 0
            while True:
                chunk = await self.run(next, parts, None)
                if chunk is None or gone.is_set():
                    break
                await send({"type": "http.response.body", "body": chunk, "more_body": True})
                sent += len(chunk)
            if gone.is_set():
                return
            if length is not None and sent < length:
                # A stream that ended short (the API process's range answer failed): the connection
                # closes without completing the body, as the stdlib frontend's does, and the browser
                # asks again from where it got to.
                transport = getattr(getattr(send, "__self__", None), "transport", None)
                if transport is not None:
                    transport.close()
                    return
            await send({"type": "http.response.body", "body": b"", "more_body": False})
        finally:
            watcher.cancel()
            # (an unfinished stream counts as cancelled, as a lost connection does in the stdlib frontend)
            await self.run(parts.close)

    async def websocket(self, path, scope, receive, send):
        """/api/ws (DESIGN "WebSocket transport"): the handshake's policy, then the browser's calls
        until the socket ends, answered as the stdlib frontend answers them: one message at a
        time, so an answer that cannot be written within WS_TIMEOUT stops the reading and ends the
        socket, and a socket idle for WS_TIMEOUT ends too."""
        headers = Headers((k.decode("latin-1"), v.decode("latin-1")) for k, v in scope["headers"])
        query = scope.get("query_string", b"").decode("latin-1")
        stats = self.viewer.stats
        if path != "/api/ws" or self.websocket_refused:
            await self.deny(scope, send, 404, {"error": "Not found"})
            return
        refused = self.websocket_refusal(headers, query)
        if refused:
            await self.deny(scope, send, *refused)
            return
        if (await receive())["type"] != "websocket.connect":
            return
        stats["ws_connections"] += 1
        await send({"type": "websocket.accept"})
        loop = asyncio.get_running_loop()
        # (uvicorn's protocol object, whose transport drop_sockets aborts: no ASGI message ends a
        # connection without a close frame)
        conn = DroppedSocket(loop, getattr(getattr(send, "__self__", None), "transport", None))
        stats["ws_bytes_in"] += len(scope.get("raw_path") or b"") + 2 + sum(len(k) + len(v) + 4 for k, v in scope["headers"])
        ended = threading.Event()

        def write(payload):
            """(any thread but the loop's) send one text message, or end the socket"""
            if ended.is_set():
                raise OSError("socket ended")
            future = asyncio.run_coroutine_threadsafe(send({"type": "websocket.send", "text": payload.decode()}), loop)
            try:
                future.result(http_viewer.WS_TIMEOUT)
            except Exception:
                future.cancel()
                ended.set()
                conn.shutdown()
                raise OSError("could not write an answer")
            stats["ws_bytes_out"] += len(payload) + (2 if len(payload) < 126 else 4 if len(payload) < 65536 else 10)

        message = self.socket_calls(write)
        with self.sockets_lock:
            self.sockets.add(conn)
        try:
            while not ended.is_set():
                try:
                    event = await asyncio.wait_for(receive(), http_viewer.WS_TIMEOUT)
                except asyncio.TimeoutError:
                    conn.shutdown()
                    break
                if event["type"] == "websocket.disconnect":
                    break
                if event.get("text") is None:
                    raise SocketClosed(1003)
                payload = event["text"].encode()
                stats["ws_bytes_in"] += len(payload) + (6 if len(payload) < 126 else 8 if len(payload) < 65536 else 14)
                await self.run(message, payload)
        except SocketClosed as e:
            if e.code is not None and not ended.is_set():
                try:
                    await send({"type": "websocket.close", "code": e.code})
                    # (and the connection, as the stdlib frontend ends it, without waiting for the
                    # browser's close frame)
                    if conn.transport is not None:
                        conn.transport.close()
                except Exception:
                    pass
        except Exception:
            pass  # a lost connection
        finally:
            ended.set()
            with self.sockets_lock:
                self.sockets.discard(conn)

    @staticmethod
    async def deny(scope, send, code, body):
        """Refuse a WebSocket handshake with an HTTP answer (the ASGI denial-response extension),
        or a bare refusal (403) where the server does not offer it"""
        if "websocket.http.response" in scope.get("extensions", {}):
            data = json.dumps(body).encode()
            await send({"type": "websocket.http.response.start", "status": code,
                        "headers": [(b"content-type", b"application/json"), (b"content-length", str(len(data)).encode())]})
            await send({"type": "websocket.http.response.body", "body": data})
        else:
            await send({"type": "websocket.close"})
