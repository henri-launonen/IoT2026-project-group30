"""Publish simulated MQTT rooms and run Android benchmark commands.

Install with: python -m pip install "paho-mqtt>=2,<3"
Run with: python scripts/mqtt_publisher.py --rooms 1 2 3

Every room named by --rooms has the same independent publisher behavior and
its own MQTT client connection: status/readings batches, heartbeats, and
benchmark command handling. Benchmark commands for rooms not named by --rooms
are ignored, and they do not publish.

Copy scripts/mqtt_credentials.example.json to scripts/mqtt_credentials.json
and fill in the broker settings. MQTT_HOST, MQTT_PORT, MQTT_USERNAME, and
MQTT_PASSWORD can also be set in the environment and override the file.
Use --once for one normal batch per selected room. Do not use --once when
running benchmarks from the Android app.
"""

import argparse
from dataclasses import dataclass
import json
import os
from pathlib import Path
import random
import threading
import time
import uuid

import paho.mqtt.client as mqtt


HEARTBEAT_INTERVAL_S = 10.0
PUBLISH_TIMEOUT_S = 10.0


def _log_event(message, with_milliseconds=False):
    now = time.time()
    timestamp = time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(now))
    if with_milliseconds:
        timestamp += f".{int((now % 1) * 1000):03d}"
    print(f"{timestamp} {message}", flush=True)


@dataclass(frozen=True)
class BenchmarkCommand:
    run_id: str
    duration_ms: int
    interval_ms: int
    payload_bytes: int

    @classmethod
    def from_json(cls, payload):
        data = json.loads(payload)
        if not isinstance(data, dict):
            raise ValueError("Benchmark command must be a JSON object")

        run_id = data.get("runId")
        if not isinstance(run_id, str) or not run_id:
            raise ValueError("runId must be a non-empty string")

        values = {}
        for json_name, field_name in (
            ("durationMs", "duration_ms"),
            ("intervalMs", "interval_ms"),
            ("payloadBytes", "payload_bytes"),
        ):
            value = data.get(json_name)
            if isinstance(value, bool) or not isinstance(value, int) or value <= 0:
                raise ValueError(f"{json_name} must be a positive integer")
            values[field_name] = value

        return cls(run_id=run_id, **values)

    @property
    def message_count(self):
        """Return ceil(duration / interval), matching the Android protocol."""
        return (self.duration_ms + self.interval_ms - 1) // self.interval_ms


def _json_bytes(value):
    return json.dumps(value, separators=(",", ":"), ensure_ascii=True).encode("utf-8")


def make_benchmark_payload(command, sequence, sent_at):
    """Build a data message with exactly the requested encoded byte size."""
    payload = {
        "runId": command.run_id,
        "sequence": sequence,
        "sentAt": sent_at,
        "payload": "",
    }
    padding = command.payload_bytes - len(_json_bytes(payload))
    if padding < 0:
        raise ValueError(
            f"payloadBytes={command.payload_bytes} is too small for benchmark metadata"
        )

    # ASCII padding increases the encoded size by exactly the requested amount.
    payload["payload"] = "x" * padding
    encoded = _json_bytes(payload)
    if len(encoded) != command.payload_bytes:
        raise RuntimeError("Could not construct the requested benchmark payload size")
    return encoded


def _publish_and_wait(client, topic, payload, retain=False):
    """Publish one control/normal message and wait for its QoS 1 acknowledgement."""
    info = client.publish(topic, payload, qos=1, retain=retain)
    if info.rc != mqtt.MQTT_ERR_SUCCESS:
        raise RuntimeError(f"Publish failed for {topic}: {info.rc}")
    info.wait_for_publish(timeout=PUBLISH_TIMEOUT_S)
    if not info.is_published():
        raise RuntimeError(f"Publish timed out for {topic}")
    return info


class RoomPublisher:
    """Independent normal and benchmark publisher for one selected room."""

    def __init__(self, client, room_id, stop_event, batch_interval_s, once=False):
        self.client = client
        self.room_id = room_id
        self.stop_event = stop_event
        self.batch_interval_s = batch_interval_s
        self.once = once
        self.temperature = random.uniform(19, 30)
        self.humidity = random.uniform(30, 80)

        self._thread = None
        self._benchmark_lock = threading.Lock()
        self._benchmark_thread = None
        self._benchmark_cancel = None
        self._benchmark_run_id = None
        self._benchmark_active = threading.Event()

    def start(self):
        if self._thread is not None:
            return
        self._thread = threading.Thread(
            target=self._run,
            name=f"room-{self.room_id}",
            daemon=True,
        )
        self._thread.start()

    def join(self):
        if self._thread is not None:
            self._thread.join()

    def stop(self):
        with self._benchmark_lock:
            cancel = self._benchmark_cancel
            benchmark_thread = self._benchmark_thread
        if cancel is not None:
            cancel.set()
        if (
            benchmark_thread is not None
            and benchmark_thread is not threading.current_thread()
        ):
            benchmark_thread.join(timeout=PUBLISH_TIMEOUT_S * 2 + 2)
        if self._thread is not None and self._thread is not threading.current_thread():
            self._thread.join(timeout=PUBLISH_TIMEOUT_S + 2)

    def _log_error(self, operation, exc):
        print(f"Room {self.room_id} {operation} failed: {exc}", flush=True)

    def _run(self):
        """Publish normal batches and heartbeats without blocking other rooms."""
        started = time.monotonic()
        next_batch = started
        next_heartbeat = started
        batch_index = 0
        heartbeat_index = 0

        while not self.stop_event.is_set():
            now = time.monotonic()
            if now >= next_heartbeat:
                try:
                    self.publish_heartbeat()
                except Exception as exc:
                    self._log_error("heartbeat", exc)
                heartbeat_index += 1
                next_heartbeat = started + heartbeat_index * HEARTBEAT_INTERVAL_S

            if now >= next_batch:
                if not self._benchmark_active.is_set():
                    try:
                        self.publish_batch(int(time.time() * 1000))
                    except Exception as exc:
                        # A failed room must not stop other rooms or this worker.
                        self._log_error("batch", exc)
                batch_index += 1
                next_batch = started + batch_index * self.batch_interval_s
                if self.once:
                    return

            timeout = max(0.0, min(next_batch, next_heartbeat) - time.monotonic())
            self.stop_event.wait(timeout)

    def publish_batch(self, timestamp):
        self.temperature = max(
            18, min(32, self.temperature + random.uniform(-0.7, 0.7))
        )
        self.humidity = max(25, min(85, self.humidity + random.uniform(-3, 3)))

        # Illustrative thresholds for the UI, not an air-quality assessment.
        if self.temperature >= 28 or self.humidity >= 70:
            status = "RED"
        elif self.temperature >= 24 or self.humidity >= 55:
            status = "YELLOW"
        else:
            status = "GREEN"

        readings = {
            "temperature": round(self.temperature, 1),
            "humidity": round(self.humidity, 1),
            "co2": None,
            "co": None,
            "pm25": None,
            "pm10": None,
            "timestamp": timestamp,
        }
        messages = {
            "status": {"status": status, "timestamp": timestamp},
            "readings": readings,
        }
        for kind, payload in messages.items():
            topic = f"rooms/{self.room_id}/{kind}"
            encoded = json.dumps(payload)
            _publish_and_wait(self.client, topic, encoded, retain=True)
            print(f"{topic}: {encoded}", flush=True)

    def publish_heartbeat(self):
        payload = {
            "roomId": self.room_id,
            "timestamp": int(time.time() * 1000),
        }
        _publish_and_wait(
            self.client,
            f"rooms/{self.room_id}/heartbeat",
            json.dumps(payload),
            retain=True,
        )

    def start_benchmark(self, command):
        if self.stop_event.is_set():
            return

        with self._benchmark_lock:
            current = self._benchmark_thread
            if current is not None and current.is_alive():
                if self._benchmark_run_id == command.run_id:
                    return
                if self._benchmark_cancel is not None:
                    self._benchmark_cancel.set()

            cancel = threading.Event()
            thread = threading.Thread(
                target=self._run_benchmark,
                args=(command, cancel),
                name=f"benchmark-{self.room_id}-{command.run_id}",
                daemon=True,
            )
            self._benchmark_cancel = cancel
            self._benchmark_run_id = command.run_id
            self._benchmark_thread = thread
            self._benchmark_active.set()

        thread.start()
        _log_event(
            f"Started benchmark for room {self.room_id}: "
            f"{command.message_count} messages, {command.interval_ms} ms interval, "
            f"{command.payload_bytes} byte payload"
        )

    def _wait_for_pending(self, pending):
        """Wait for data acknowledgements without delaying the publish loop."""
        deadline = time.monotonic() + PUBLISH_TIMEOUT_S
        for info in pending:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            try:
                info.wait_for_publish(timeout=remaining)
            except Exception as exc:
                print(f"Room {self.room_id} publish wait failed: {exc}", flush=True)
        return sum(1 for info in pending if info.is_published())

    def _run_benchmark(self, command, cancel):
        pending = []
        started = time.monotonic()
        window_end = started + command.duration_ms / 1000.0
        try:
            interval_s = command.interval_ms / 1000.0
            for sequence in range(command.message_count):
                if cancel.is_set() or self.stop_event.is_set():
                    return

                # Publish at monotonic deadlines; do not wait for each QoS 1 ACK.
                delay = started + sequence * interval_s - time.monotonic()
                if delay > 0 and cancel.wait(delay):
                    return
                if cancel.is_set() or self.stop_event.is_set():
                    return
                # Never publish benchmark data at or after the window boundary.
                if time.monotonic() >= window_end:
                    break

                sent_at = int(time.time() * 1000)
                payload = make_benchmark_payload(command, sequence, sent_at)
                info = self.client.publish(
                    f"rooms/{self.room_id}/benchmark/data", payload, qos=1
                )
                if info.rc != mqtt.MQTT_ERR_SUCCESS:
                    raise RuntimeError(f"Publish failed: {info.rc}")
                pending.append(info)
        except Exception as exc:
            print(f"Benchmark failed for room {self.room_id}: {exc}", flush=True)
        finally:
            # The result is reported only after the benchmark window has ended.
            remaining = window_end - time.monotonic()
            if (
                not cancel.is_set()
                and not self.stop_event.is_set()
                and remaining > 0
            ):
                cancel.wait(remaining)
            if not cancel.is_set() and not self.stop_event.is_set():
                try:
                    _log_event(
                        f"Benchmark data ACK wait started for room {self.room_id}",
                        with_milliseconds=True,
                    )
                    sent_count = self._wait_for_pending(pending)
                    _log_event(
                        f"Benchmark data ACKs for room {self.room_id}: "
                        f"{sent_count}/{len(pending)}",
                        with_milliseconds=True,
                    )
                    if not cancel.is_set() and not self.stop_event.is_set():
                        result = _json_bytes(
                            {"runId": command.run_id, "sentCount": sent_count}
                        )
                        _log_event(
                            f"Publishing benchmark result for room {self.room_id}",
                            with_milliseconds=True,
                        )
                        _publish_and_wait(
                            self.client,
                            f"rooms/{self.room_id}/benchmark/result",
                            result,
                        )
                        _log_event(
                            f"Finished benchmark for room {self.room_id}: "
                            f"{sent_count} messages; result acknowledged",
                            with_milliseconds=True,
                        )
                except Exception as exc:
                    print(
                        f"Could not publish benchmark result for room "
                        f"{self.room_id}: {exc}",
                        flush=True,
                    )

            with self._benchmark_lock:
                if self._benchmark_run_id == command.run_id:
                    self._benchmark_active.clear()
                    self._benchmark_thread = None
                    self._benchmark_cancel = None
                    self._benchmark_run_id = None


def read_broker_settings(parser):
    credentials_path = Path(__file__).with_name("mqtt_credentials.json")
    try:
        settings = json.loads(credentials_path.read_text(encoding="utf-8-sig"))
    except FileNotFoundError:
        settings = {}
    except (OSError, ValueError):
        parser.error(f"Could not read {credentials_path.name}. Check that it is valid JSON.")

    if not isinstance(settings, dict):
        parser.error(f"{credentials_path.name} must contain a JSON object.")

    for name in ("MQTT_HOST", "MQTT_USERNAME", "MQTT_PASSWORD", "MQTT_PORT"):
        if name in os.environ:
            settings[name] = os.environ[name]

    missing = [
        name
        for name in ("MQTT_HOST", "MQTT_USERNAME", "MQTT_PASSWORD")
        if not isinstance(settings.get(name), str) or not settings[name]
    ]
    if missing:
        parser.error(
            f"Set {', '.join(missing)} in the environment or copy "
            f"mqtt_credentials.example.json to {credentials_path.name} and fill it in."
        )

    try:
        port = int(str(settings.get("MQTT_PORT", 8883)))
    except ValueError:
        parser.error("MQTT_PORT must be an integer from 1 to 65535.")
    if not 1 <= port <= 65535:
        parser.error("MQTT_PORT must be an integer from 1 to 65535.")

    return settings["MQTT_HOST"], port, settings["MQTT_USERNAME"], settings["MQTT_PASSWORD"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rooms", nargs="+", default=[str(i) for i in range(1, 10)])
    parser.add_argument(
        "--interval", type=float, default=30.0, help="Seconds between normal batches"
    )
    parser.add_argument("--once", action="store_true", help="Publish one batch and exit")
    args = parser.parse_args()

    if args.interval <= 0:
        parser.error("--interval must be positive")
    if not args.rooms or any(
        not room or any(char in room for char in "/+#") for room in args.rooms
    ):
        parser.error("Room IDs must be non-empty and cannot contain /, + or #")
    if len(set(args.rooms)) != len(args.rooms):
        parser.error("Room IDs must be unique")

    host, port, username, password = read_broker_settings(parser)

    stop_event = threading.Event()
    subscribed = threading.Event()
    connection_errors = []
    clients = {}
    connected_events = {}
    for index, room_id in enumerate(args.rooms):
        client = mqtt.Client(
            mqtt.CallbackAPIVersion.VERSION2,
            client_id=f"sim-{index}-" + uuid.uuid4().hex[:16],
        )
        client.username_pw_set(username, password)
        client.tls_set()
        clients[room_id] = client
        connected_events[room_id] = threading.Event()

    # The last room's client handles commands for every selected room. Other
    # clients are connected before it so commands cannot arrive too early.
    command_room_id = args.rooms[-1]
    command_client = clients[command_room_id]
    room_publishers = {
        room_id: RoomPublisher(
            client=clients[room_id],
            room_id=room_id,
            stop_event=stop_event,
            batch_interval_s=args.interval,
            once=args.once,
        )
        for room_id in args.rooms
    }

    _log_event(
        f"MQTT target {host}:{port}, username {username}, "
        f"selected rooms {', '.join(args.rooms)}"
    )
    _log_event(f"MQTT clients created: {len(clients)} (one per room)")

    def make_on_connect(room_id):
        def on_connect(client, userdata, flags, reason_code, properties):
            if room_id == command_room_id:
                subscribed.clear()
            if reason_code.is_failure:
                connection_errors.append(
                    f"Room {room_id} connection failed: {reason_code}"
                )
                connected_events[room_id].set()
                if room_id == command_room_id:
                    subscribed.set()
                return
            if room_id == command_room_id:
                try:
                    # One subscription avoids per-room SUBACK races. on_message
                    # below filters commands to the rooms selected by --rooms.
                    client.subscribe("rooms/+/benchmark/command", qos=1)
                except Exception as exc:
                    connection_errors.append(str(exc))
                    subscribed.set()
            connected_events[room_id].set()

        return on_connect

    def make_on_disconnect(room_id):
        def on_disconnect(client, userdata, flags, reason_code, properties):
            connected_events[room_id].clear()
            if room_id == command_room_id:
                subscribed.clear()

        return on_disconnect

    def on_subscribe(client, userdata, mid, reason_code_list, properties):
        if any(getattr(code, "is_failure", False) for code in reason_code_list):
            connection_errors.append("Benchmark command subscription failed")
        else:
            _log_event("Benchmark command subscription ready")
        subscribed.set()

    def on_message(client, userdata, message):
        parts = message.topic.split("/")
        if (
            len(parts) != 4
            or parts[0] != "rooms"
            or parts[2] != "benchmark"
            or parts[3] != "command"
        ):
            return
        room = room_publishers.get(parts[1])
        if room is None:
            _log_event(f"Ignoring benchmark command for unselected room {parts[1]}")
            return
        _log_event(f"Benchmark command received for room {parts[1]}")
        try:
            room.start_benchmark(BenchmarkCommand.from_json(message.payload))
        except Exception as exc:
            print(f"Invalid benchmark command on {message.topic}: {exc}", flush=True)

    for room_id, client in clients.items():
        client.on_connect = make_on_connect(room_id)
        client.on_disconnect = make_on_disconnect(room_id)
    command_client.on_subscribe = on_subscribe
    command_client.on_message = on_message

    try:
        # Connect every publishing client before enabling command subscription.
        for room_id, client in clients.items():
            if room_id == command_room_id:
                continue
            client.connect(host, port, keepalive=60)
            client.loop_start()

        deadline = time.monotonic() + 15
        for room_id, event in connected_events.items():
            if room_id == command_room_id:
                continue
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not event.wait(remaining):
                raise RuntimeError(f"Timed out connecting to broker for room {room_id}.")
        if connection_errors:
            raise RuntimeError(f"Publisher initialization failed: {connection_errors[0]}")

        command_client.connect(host, port, keepalive=60)
        command_client.loop_start()
        if not connected_events[command_room_id].wait(timeout=15):
            raise RuntimeError("Timed out connecting to the broker for command client.")
        if not subscribed.wait(timeout=15):
            raise RuntimeError("Timed out subscribing to benchmark commands.")
        if connection_errors:
            raise RuntimeError(f"Publisher initialization failed: {connection_errors[0]}")

        for room in room_publishers.values():
            room.start()

        if args.once:
            for room in room_publishers.values():
                room.join()
        else:
            while not stop_event.wait(1):
                pass
    except KeyboardInterrupt:
        print("\nStopping publisher.")
    finally:
        stop_event.set()
        for room in room_publishers.values():
            room.stop()
        for client in clients.values():
            try:
                client.disconnect()
            except Exception:
                pass
            try:
                client.loop_stop()
            except Exception:
                pass


if __name__ == "__main__":
    main()
