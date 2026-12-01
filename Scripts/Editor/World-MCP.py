"""Small sequential Streamable HTTP MCP client for the engine's loopback server.

Each invocation owns a session from initialization through teardown. It never
retries a tool call, which may already have changed the editor before failing.
"""
import argparse
from http.client import HTTPConnection, HTTPException
import json
from pathlib import Path
import sys


PROTOCOL_VERSION = "2025-11-25"


def exchange(port, http_method, version, session=None, body=None, timeout=180):
    headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream",
               "Mcp-Protocol-Version": version, "Connection": "close"}
    if session:
        headers["Mcp-Session-Id"] = session
    connection = HTTPConnection("127.0.0.1", port, timeout=timeout)
    try:
        connection.request(http_method, "/mcp", body, headers)
        response = connection.getresponse()
        response_bytes = response.read()
        if not 200 <= response.status < 300:
            raise RuntimeError(f"MCP HTTP {response.status}: {response_bytes.decode('utf-8', errors='replace')}")
        response_text = "" if http_method == "DELETE" else response_bytes.decode("utf-8")
        return response_text, response.getheader("Mcp-Session-Id", session)
    finally:
        connection.close()


def request(port, method, params=None, session=None, identifier=1, version=PROTOCOL_VERSION):
    message = {"jsonrpc": "2.0", "method": method}
    if identifier is not None:
        message["id"] = identifier
    if params is not None:
        message["params"] = params
    body, new_session = exchange(port, "POST", version, session, json.dumps(message).encode("utf-8"))
    if body.startswith("event:") or body.startswith("data:"):
        messages = [json.loads(line[5:].strip()) for line in body.splitlines() if line.startswith("data:")]
        reply = next((item for item in messages if item.get("id") == identifier), None)
        if identifier is not None and reply is None:
            raise RuntimeError(f"MCP response missing reply for {method}")
        return reply or {}, new_session
    return (json.loads(body) if body.strip() else {}), new_session


def invoke(port, method, params):
    initialized, session = request(port, "initialize", {"protocolVersion": PROTOCOL_VERSION, "capabilities": {},
        "clientInfo": {"name": "ProjectJ-WorldAuthoring", "version": "1"}})
    version = PROTOCOL_VERSION
    try:
        if "error" in initialized:
            raise RuntimeError(initialized)
        if not session:
            raise RuntimeError("MCP initialize response missing Mcp-Session-Id")
        version = initialized["result"]["protocolVersion"]
        request(port, "notifications/initialized", session=session, identifier=None, version=version)
        if method == "initialize":
            return initialized
        result, _ = request(port, method, params, session, 2, version)
        return result
    finally:
        if session:
            try:
                exchange(port, "DELETE", version, session, timeout=5)
            except (OSError, HTTPException, RuntimeError) as error:
                # A failed teardown must not hide a call that already mutated the editor.
                print(f"MCP session cleanup failed: {error}", file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--method", default="tools/list")
    params_input = parser.add_mutually_exclusive_group()
    params_input.add_argument("--params", default="{}")
    params_input.add_argument("--params-file", type=Path)
    params_input.add_argument("--params-stdin", action="store_true")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()
    params_text = args.params
    if args.params_file:
        params_text = args.params_file.read_text(encoding="utf-8-sig")
    elif args.params_stdin:
        params_text = sys.stdin.buffer.read().decode("utf-8-sig")
    params = json.loads(params_text)
    result = invoke(args.port, args.method, params)
    encoded = json.dumps(result, ensure_ascii=False, indent=2)
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(encoded, encoding="utf-8")
    rpc_error = result.get("error")
    tool_error = result.get("result", {}).get("isError", False)
    if args.quiet:
        print(json.dumps({"output": str(args.output), "error": rpc_error, "tool_error": tool_error}))
    else:
        print(encoded)
    return 1 if rpc_error or tool_error else 0


if __name__ == "__main__":
    sys.exit(main())
