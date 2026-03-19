"""
EDM Serial Protocol Interface

Handles communication with ArduinoEDM firmware via serial port.
Parses STAT and EVT messages, sends CMD messages.
"""

import json
import serial
import threading
import time
from typing import Any, Callable, Optional
from dataclasses import dataclass, asdict
from enum import Enum
import logging

logger = logging.getLogger(__name__)


class ConnectionState(Enum):
    OFFLINE = "OFFLINE"
    ONLINE = "ONLINE"
    LINK_LOST = "LINK_LOST"


@dataclass
class EDMStat:
    """Status telemetry snapshot from firmware"""
    pos: float = 0.0
    target: float = 0.0
    sps: float = 0.0
    gap_state: str = "OPEN"
    gap_signal: int = 0
    hx_delta: int = 0
    lim_l: bool = False
    lim_u: bool = False
    alarm: bool = False
    fault: bool = False
    locked: bool = False
    sim: bool = False
    cycle_done: bool = False


@dataclass
class EDMEvent:
    """Event log entry from firmware"""
    timestamp: float = 0.0
    code: str = ""
    level: str = "INFO"
    message: str = ""


class EDMSerial:
    """
    Serial interface to ArduinoEDM firmware.
    
    Spawns a background thread to read STAT/EVT messages.
    Provides thread-safe callbacks for state changes.
    """

    def __init__(self, port: str = "/dev/ttyUSB0", baudrate: int = 115200):
        self.port = port
        self.baudrate = baudrate
        self.serial_port: Optional[serial.Serial] = None
        self.is_running = False
        self.thread: Optional[threading.Thread] = None

        self.curr_stat = EDMStat()
        self.curr_cfg: dict[str, str] = {}
        self.conn_state = ConnectionState.OFFLINE
        self._cmd_id = 1
        self._cmd_lock = threading.Lock()
        self._last_heartbeat_sent = 0.0

        # Callbacks
        self.on_stat_changed: Callable[[EDMStat], None] = lambda s: None
        self.on_event: Callable[[EDMEvent], None] = lambda e: None
        self.on_conn_changed: Callable[[ConnectionState], None] = lambda c: None
        self.on_cfg_changed: Callable[[dict[str, str]], None] = lambda cfg: None
        self.on_log_line: Callable[[str], None] = lambda line: None
        self.on_ack: Callable[[int, str], None] = lambda cmd_id, op: None
        self.on_err: Callable[[int, str, str], None] = lambda cmd_id, op, detail: None

        self._stat_lock = threading.Lock()
        self._conn_lock = threading.Lock()
        self.message_counts: dict[str, int] = {
            "STAT": 0,
            "EVT": 0,
            "ACK": 0,
            "ERR": 0,
            "RSP": 0,
            "HB": 0,
            "CRC_ERR": 0,
        }

    def connect(self) -> bool:
        """Open serial port and start read thread"""
        try:
            self.serial_port = serial.Serial(
                port=self.port,
                baudrate=self.baudrate,
                timeout=0.1,
            )
            self.serial_port.reset_input_buffer()
            self.serial_port.reset_output_buffer()

            self._send_raw("P1")
            self._send_heartbeat()
            self.send_cmd("GET_CFG")
            self.send_cmd("GET_STATUS")

            self.is_running = True
            self.thread = threading.Thread(target=self._read_loop, daemon=True)
            self.thread.start()

            with self._conn_lock:
                self.conn_state = ConnectionState.ONLINE
            self.on_conn_changed(ConnectionState.ONLINE)

            logger.info(f"Connected to {self.port}")
            return True
        except Exception as e:
            logger.error(f"Failed to connect to {self.port}: {e}")
            with self._conn_lock:
                self.conn_state = ConnectionState.OFFLINE
            self.on_conn_changed(ConnectionState.OFFLINE)
            return False

    def disconnect(self):
        """Close serial port and stop read thread"""
        self.is_running = False
        if self.thread:
            self.thread.join(timeout=2.0)
        if self.serial_port:
            try:
                if self.serial_port.is_open:
                    self._send_raw("P0")
                self.serial_port.close()
            except Exception:
                pass
        with self._conn_lock:
            self.conn_state = ConnectionState.OFFLINE
        self.on_conn_changed(ConnectionState.OFFLINE)
        logger.info("Disconnected")

    def send_cmd(self, op: str, args: Optional[str] = None) -> int:
        """
        Send a structured panel command: CMD,id,OP,args...
        Returns the command id (> 0) if sent successfully, 0 on failure.
        """
        if not self.serial_port or not self.serial_port.is_open:
            logger.error("Serial port not open")
            return 0

        try:
            cmd_id = self._next_cmd_id()
            if args:
                msg = f"CMD,{cmd_id},{op},{args}\n"
            else:
                msg = f"CMD,{cmd_id},{op}\n"
            self.serial_port.write(msg.encode("utf-8"))
            logger.debug(f"Sent: {msg.strip()}")
            return cmd_id
        except Exception as e:
            logger.error(f"Failed to send command: {e}")
            return 0

    def _next_cmd_id(self) -> int:
        with self._cmd_lock:
            cmd_id = self._cmd_id
            self._cmd_id += 1
            return cmd_id

    def _send_raw(self, msg: str) -> bool:
        if not self.serial_port or not self.serial_port.is_open:
            return False
        try:
            self.serial_port.write(f"{msg}\n".encode("utf-8"))
            logger.debug(f"Sent raw: {msg}")
            return True
        except Exception as e:
            logger.error(f"Failed to send raw message: {e}")
            return False

    def _send_heartbeat(self) -> bool:
        self._last_heartbeat_sent = time.monotonic()
        self.message_counts["HB"] += 1
        return self._send_raw(f"HB,{int(time.time() * 1000)}")

    def get_stat(self) -> EDMStat:
        """Get current telemetry snapshot (thread-safe)"""
        with self._stat_lock:
            return EDMStat(**asdict(self.curr_stat))

    def get_message_counts(self) -> dict[str, int]:
        return dict(self.message_counts)

    def get_last_heartbeat_age_ms(self) -> int:
        if self._last_heartbeat_sent <= 0.0:
            return -1
        return int((time.monotonic() - self._last_heartbeat_sent) * 1000)

    def _read_loop(self):
        """Background thread: reads messages and automatically reconnects on link loss."""
        while self.is_running:
            # --- reconnect phase: port is closed or was never opened ---
            if not self.serial_port or not self.serial_port.is_open:
                if not self._try_reopen():
                    time.sleep(2.0)
                    continue

            try:
                if time.monotonic() - self._last_heartbeat_sent >= 0.5:
                    self._send_heartbeat()

                line = self.serial_port.readline()
                if not line:
                    continue

                msg = line.decode('utf-8').strip()
                if not msg:
                    continue

                logger.debug(f"Received: {msg}")
                if not (msg.startswith("STAT,") or msg.startswith("HB,")):
                    self.on_log_line(f"RX {msg}")

                # Parse message type based on first character or prefix
                if msg.startswith("STAT,"):
                    self.message_counts["STAT"] += 1
                    self._parse_stat(msg)
                elif msg.startswith("EVT,"):
                    self.message_counts["EVT"] += 1
                    self._parse_event(msg)
                elif msg.startswith("RSP,"):
                    self.message_counts["RSP"] += 1
                    self._parse_rsp(msg)
                elif msg.startswith("ACK"):
                    self.message_counts["ACK"] += 1
                    parts = msg.split(",", 3)
                    if len(parts) >= 3:
                        try:
                            ack_id = int(parts[1])
                            ack_op = parts[2]
                            if ack_id > 0:
                                self.on_ack(ack_id, ack_op)
                        except ValueError:
                            pass
                    if not msg.startswith("ACK,0,HB"):
                        logger.info(f"ACK: {msg}")
                elif msg.startswith("ERR"):
                    self.message_counts["ERR"] += 1
                    if "BAD_CRC" in msg:
                        self.message_counts["CRC_ERR"] += 1
                    parts = msg.split(",", 4)
                    if len(parts) >= 3:
                        try:
                            err_id = int(parts[1])
                            err_op = parts[2]
                            if len(parts) >= 5:
                                err_detail = f"{parts[3]}: {parts[4]}"
                            elif len(parts) == 4:
                                err_detail = parts[3]
                            else:
                                err_detail = ""
                            if err_id > 0:
                                self.on_err(err_id, err_op, err_detail)
                        except ValueError:
                            pass
                    logger.error(f"ERR: {msg}")

            except Exception as e:
                logger.error(f"Serial error: {e}")
                self._handle_link_loss()
                time.sleep(2.0)

    def _handle_link_loss(self):
        """Close the port and emit LINK_LOST (idempotent)."""
        try:
            if self.serial_port:
                self.serial_port.close()
        except Exception:
            pass
        with self._conn_lock:
            if self.conn_state != ConnectionState.LINK_LOST:
                self.conn_state = ConnectionState.LINK_LOST
                self.on_conn_changed(ConnectionState.LINK_LOST)

    def _try_reopen(self) -> bool:
        """Attempt to re-open the serial port and re-send the handshake.
        Returns True if the port was opened successfully."""
        try:
            if self.serial_port:
                try:
                    self.serial_port.close()
                except Exception:
                    pass
            self.serial_port = serial.Serial(
                port=self.port,
                baudrate=self.baudrate,
                timeout=0.1,
            )
            self.serial_port.reset_input_buffer()
            self.serial_port.reset_output_buffer()
            self._send_raw("P1")
            self._send_heartbeat()
            self.send_cmd("GET_CFG")
            self.send_cmd("GET_STATUS")
            with self._conn_lock:
                self.conn_state = ConnectionState.ONLINE
            self.on_conn_changed(ConnectionState.ONLINE)
            logger.info(f"Reconnected to {self.port}")
            return True
        except Exception as e:
            logger.debug(f"Reconnect attempt failed: {e}")
            with self._conn_lock:
                if self.conn_state != ConnectionState.LINK_LOST:
                    self.conn_state = ConnectionState.LINK_LOST
                    self.on_conn_changed(ConnectionState.LINK_LOST)
            return False

    def _parse_stat(self, msg: str):
        """Parse STAT payload from firmware."""
        try:
            payload = msg[5:]

            if payload.startswith("{"):
                data = json.loads(payload)
                stat = EDMStat(
                    pos=float(data.get("pos", 0)),
                    target=float(data.get("target", 0)),
                    sps=float(data.get("sps", 0)),
                    gap_state=str(data.get("gap_state", "OPEN")),
                    gap_signal=int(data.get("gap_signal", 0)),
                    hx_delta=int(data.get("hx_delta", 0)),
                    lim_l=bool(data.get("lim_l", False)),
                    lim_u=bool(data.get("lim_u", False)),
                    alarm=bool(data.get("alarm", False)),
                    fault=bool(data.get("fault", False)),
                    locked=bool(data.get("locked", False)),
                    sim=bool(data.get("sim", False)),
                    cycle_done=bool(data.get("cycle_done", False)),
                )
            else:
                fields = payload.split(",")
                if len(fields) < 14:
                    raise ValueError(f"STAT field count too small: {len(fields)}")

                stat = EDMStat(
                    pos=float(fields[1]),
                    target=float(fields[2]),
                    sps=float(fields[3]),
                    gap_state=fields[4],
                    gap_signal=int(fields[5]),
                    hx_delta=int(fields[6]),
                    lim_l=self._parse_bool(fields[7]),
                    lim_u=self._parse_bool(fields[8]),
                    alarm=self._parse_bool(fields[9]),
                    locked=self._parse_bool(fields[10]),
                    fault=self._parse_bool(fields[11]),
                    sim=self._parse_bool(fields[12]),
                    cycle_done=self._parse_bool(fields[13]),
                )

            with self._stat_lock:
                self.curr_stat = stat

            self.on_stat_changed(self.curr_stat)

        except Exception as e:
            logger.error(f"Failed to parse STAT: {e}")

    def _parse_event(self, msg: str):
        """Parse EVT payload from firmware."""
        try:
            payload = msg[4:]
            if payload.startswith("{"):
                data = json.loads(payload)
                evt = EDMEvent(
                    timestamp=float(data.get("ts", 0)),
                    code=str(data.get("code", "")),
                    level=str(data.get("level", "INFO")),
                    message=str(data.get("msg", "")),
                )
            else:
                fields = payload.split(",", 3)
                if len(fields) < 4:
                    raise ValueError(f"EVT field count too small: {len(fields)}")
                timestamp, code, level, message = fields
                evt = EDMEvent(
                    timestamp=float(timestamp),
                    code=code,
                    level=level,
                    message=message,
                )

            self.on_event(evt)

        except Exception as e:
            logger.error(f"Failed to parse EVT: {e}")

    def _parse_rsp(self, msg: str):
        """Parse RSP payloads such as GET_CFG snapshots."""
        try:
            _, _cmd_id, op, payload = msg.split(",", 3)
            if op != "GET_CFG":
                logger.info(f"RSP {op}: {payload}")
                return

            cfg: dict[str, str] = {}
            for item in payload.split(";"):
                if not item or "=" not in item:
                    continue
                key, value = item.split("=", 1)
                cfg[key] = value

            self.curr_cfg = cfg
            self.on_cfg_changed(dict(cfg))
            logger.info(f"Config updated: {cfg}")
        except Exception as e:
            logger.error(f"Failed to parse RSP: {e}")

    @staticmethod
    def _parse_bool(value: str) -> bool:
        return value.strip() in {"1", "true", "True", "TRUE", "on", "ON"}
