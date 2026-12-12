#!/usr/bin/env python3
"""Decode AXI SRAM snapshots from display bring-up images 07 and 09–13."""

import argparse
from collections import Counter
from pathlib import Path
import struct

READS_07 = (0x04, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0xDA, 0xDB, 0xDC)
READS_ST = (0x04, 0x09, 0x0A, 0x0B, 0x0C, 0xDA, 0xDB, 0xDC)
READS_ILI = (*READS_ST, 0xD3)
REPLY_LENGTHS = {0x04: 3, 0x09: 4, 0xD3: 3}
SAMPLE_SIZE = 12
FRAME_BYTES = 240 * 320 * 2
RECT_BYTES = 40 * 32 * 2
DMA_ERRORS = {
    0: "OK", 0x50: "DMA_BAD_ARGUMENT", 0x51: "DMA_BUSY", 0x52: "DMA_STREAM",
    0x53: "DMA_MUX", 0x54: "DMA_SPI", 0x55: "DMA_TIMEOUT", 0x56: "DMA_SETUP",
    0x57: "DMA_ABORT", 0x58: "DMA_CLOCK", 0x59: "DMA_CYCLE_COUNTER", 0x5A: "DMA_CS_LOW",
    0x5B: "DMA_FIFO_ERROR", 0x5C: "DMA_FIFO_PREFILL_TIMEOUT",
    0x5D: "DMA_SPI_PRIME_TIMEOUT", 0x5E: "DMA_INTEGRITY",
}
DMA_PROFILES = ("control", "word", "word-incr4", "word-vhigh", "word-fifo-half",
                "word-spi4", "word-spi8", "word-prime", "highspeed-optimized")
DMA_EARLY_STAGES = (
    "not started", "Startup", "GPIO initialization", "Clock configuration", "PLL ready",
    "SPI initialization", "LCD hardware reset", "LCD command initialization", "DMA initialization",
    "DMAMUX initialization", "First DMA transfer", "First completed frame",
)


def dma_stage_name(stage):
    return DMA_EARLY_STAGES[stage] if stage < len(DMA_EARLY_STAGES) else "unknown"


def dma_spi_registers(snapshot):
    def names(value, entries):
        return [name for bit, name in entries if value & (1 << bit)]

    cr, fcr, spi_sr = (snapshot[key] for key in ("stream_cr", "fcr", "spi_sr"))
    cr1, cr2 = snapshot["spi_cr1"], snapshot["spi_cr2"]
    cfg1, cfg2 = snapshot["spi_cfg1"], snapshot["spi_cfg2"]
    return {
        "DMA_LISR": {"flags": names(snapshot["dma_lisr"], (
            (0, "FEIF0"), (2, "DMEIF0"), (3, "TEIF0"), (4, "HTIF0"), (5, "TCIF0"),
        ))},
        "DMA_S0CR": {
            "flags": names(cr, ((0, "EN"), (1, "DMEIE"), (2, "TEIE"), (3, "HTIE"),
                                (4, "TCIE"), (5, "PFCTRL"), (8, "CIRC"), (9, "PINC"),
                                (10, "MINC"), (15, "PINCOS"), (18, "DBM"), (19, "CT"), (20, "TRBUFF"))),
            "DIR": (cr >> 6) & 3, "PSIZE": (cr >> 11) & 3, "MSIZE": (cr >> 13) & 3,
            "PL": (cr >> 16) & 3, "PBURST": (cr >> 21) & 3, "MBURST": (cr >> 23) & 3,
        },
        "DMA_S0FCR": {
            "mode": "FIFO" if fcr & 4 else "Direct", "FEIE": (fcr >> 7) & 1,
            "FTH": fcr & 3, "FS": (fcr >> 3) & 7,
        },
        "SPI_SR": {"flags": names(spi_sr, tuple(enumerate((
            "RXP", "TXP", "DXP", "EOT", "TXTF", "UDR", "OVR", "CRCE", "TIFRE",
            "MODF", "TSERF", "SUSP", "TXC",
        ))) + ((15, "RXWNE"),)), "RXPLVL": (spi_sr >> 13) & 3, "CTSIZE": spi_sr >> 16},
        "SPI_CR1": {"flags": names(cr1, ((0, "SPE"), (8, "MASRX"), (9, "CSTART"),
                                         (10, "CSUSP"), (11, "HDDIR"), (12, "SSI"),
                                         (14, "RCRCINI"), (15, "TCRCINI"), (16, "IOLOCK")))},
        "SPI_CR2": {"TSIZE": cr2 & 0xFFFF, "TSER": cr2 >> 16},
        "SPI_CFG1": {
            "flags": names(cfg1, ((14, "RXDMAEN"), (15, "TXDMAEN"), (22, "CRCEN"))),
            "DSIZE": (cfg1 & 31) + 1, "FTHLV": ((cfg1 >> 5) & 15) + 1,
            "CRCSIZE": ((cfg1 >> 16) & 31) + 1, "MBR_div": 2 << ((cfg1 >> 28) & 7),
            "UDRCFG": (cfg1 >> 9) & 3, "UDRDET": (cfg1 >> 11) & 3,
        },
        "SPI_CFG2": {
            "flags": names(cfg2, ((15, "IOSWP"), (22, "MASTER"), (23, "LSBFRST"), (24, "CPHA"),
                                 (25, "CPOL"), (26, "SSM"), (28, "SSIOP"), (29, "SSOE"),
                                 (30, "SSOM"), (31, "AFCNTR"))),
            "COMM": (cfg2 >> 17) & 3, "SP": (cfg2 >> 19) & 7, "MSSI": cfg2 & 15,
            "MIDI": (cfg2 >> 4) & 15, "mode": (cfg2 >> 24) & 3,
        },
    }


def dma_metrics(data, offset, cpu_hz):
    fields = ("sck_hz", "mode", "isolated_frames", "pipeline_frames", "rect_updates",
              "generation_bytes", "blocks", "errors", "transport_cycles", "generation_cycles",
              "pipeline_cycles", "wait_cycles", "service_cycles", "irq_cycles", "rect_cycles")
    values = dict(zip(fields, struct.unpack_from("<8I7Q", data, offset)))
    if not cpu_hz:
        return values

    def operation(name, cycles, count, payload):
        if count and cycles:
            seconds = cycles / (cpu_hz * count)
            values[name] = {"mean_ms": seconds * 1000, "payload_Bps": payload / seconds,
                            "updates_per_s": 1 / seconds}

    operation("transport", values["transport_cycles"], values["isolated_frames"], FRAME_BYTES)
    operation("pipeline", values["pipeline_cycles"], values["pipeline_frames"], FRAME_BYTES)
    operation("rect", values["rect_cycles"], values["rect_updates"], RECT_BYTES)
    if "transport" in values and values["sck_hz"]:
        values["transport"]["spi_efficiency_pct"] = (
            values["transport"]["payload_Bps"] * 800 / values["sck_hz"]
        )
    generation_s = values["generation_cycles"] / cpu_hz
    if generation_s and values["generation_bytes"]:
        values["generation_ms_per_frame_equivalent"] = (
            1000 * generation_s * FRAME_BYTES / values["generation_bytes"]
        )
    for category in ("generation", "wait", "service", "irq"):
        values[category + "_ms_total"] = values[category + "_cycles"] * 1000 / cpu_hz
    values["foreground_work_ms"] = values["generation_ms_total"] + values["service_ms_total"]
    return values


def decode_display_dma(data):
    version, = struct.unpack_from("<I", data, 4)
    size = 2048 if version == 4 else 1024
    if len(data) != size:
        raise ValueError(f"image 11 v{version} expects {size} bytes, got {len(data)}")
    fields = ("magic", "version", "stage", "cpu_hz", "sck_hz", "kernel_hz", "prescaler",
              "cache_mode", "error", "frames", "partials", "blocks", "faults", "tc_irqs",
              "error_irqs", "irq_cycles", "slot0", "slot1", "mode", "state", "tx_bytes",
              "recoveries", "pattern", "scenario")
    header = dict(zip(fields, struct.unpack_from("<24I", data)))
    snapshot_fields = ("spi_sr", "spi_cr1", "spi_cr2", "spi_cfg1", "spi_cfg2", "dma_lisr",
                       "stream_cr", "ndtr", "par", "m0ar", "fcr", "mux_ccr", "mux_csr",
                       "rcc_cr", "pllckselr", "pllcfgr", "pll1divr", "pll2divr", "spi123sel",
                       "gpio_b_idr")
    header["snapshot"] = dict(zip(snapshot_fields, struct.unpack_from("<20I", data, 96)))
    header["decoded_registers"] = dma_spi_registers(header["snapshot"])
    header["dma_rates"] = [dma_metrics(data, 176 + i * 88, header["cpu_hz"]) for i in range(8)]
    header["error_name"] = DMA_ERRORS.get(header["error"], "UNKNOWN")
    if header["version"] >= 2:
        early_fields = ("stage", "entered", "gpio_b_moder", "gpio_b_pupdr", "gpio_b_odr",
                        "gpio_b_otyper", "gpio_b_idr", "ahb4enr", "rcc_cfgr", "rcc_d2cfgr",
                        "vtor", "mpu_ctrl", "scb_ccr", "ahb1enr", "cs_initial_idr", "cs_final_idr")
        early = dict(zip(early_fields, struct.unpack_from("<16I", data, 0x370)))
        early["stage_name"] = dma_stage_name(early["stage"])
        failure_fields = ("early_stage", "rate_stage", "error", "address", "mask", "expected", "actual")
        for name, offset in (("first", 0x3B0), ("last", 0x3CC)):
            failure = dict(zip(failure_fields, struct.unpack_from("<7I", data, offset)))
            failure["stage_name"] = dma_stage_name(failure["early_stage"])
            failure["error_name"] = DMA_ERRORS.get(failure["error"], "UNKNOWN")
            early[name] = failure
        header["early"] = early
    if header["version"] >= 3:
        irq_fields = ("dbgmcu_idcode", "fifo_irq_entries", "empty_irq_entries",
                      "first_irq_lisr", "first_irq_ndtr", "probes_completed")
        header["early"].update(zip(irq_fields, struct.unpack_from("<6I", data, 0x3E8)))
    if version == 4:
        fields = ("profile", "isolated_hz", "requested_slot", "repeats",
                  "frame_base_0", "frame_base_1", "isolated_done_0", "isolated_done_1",
                  "hash_before_0", "hash_before_1", "hash_after_0", "hash_after_1",
                  "checksums_verified", "before_count", "before_slot", "before_offset",
                  "enabled_cycle", "fifo_ready_cycle", "cstart_cycle", "first_irq_cycle",
                  "fifo_ready_fcr", "fifo_ready_ndtr", "primed_ndtr", "before_ordinal")
        launch = dict(zip(fields, struct.unpack_from("<24I", data, 0x400)))
        profile = launch["profile"]
        launch["profile_name"] = DMA_PROFILES[profile] if profile < len(DMA_PROFILES) else "unknown"
        launch["before_launch"] = dict(zip(snapshot_fields, struct.unpack_from("<20I", data, 0x460)))
        launch["before_decoded"] = dma_spi_registers(launch["before_launch"])
        fields = ("before_cfgr", "before_d1cfgr", "before_d2cfgr", "before_d2ccip1r",
                  "failure_cfgr", "failure_d1cfgr", "failure_d2cfgr", "failure_d2ccip1r",
                  "completed_spi_sr", "completed_dma_flags", "completed_ndtr", "completed_count")
        launch.update(zip(fields, struct.unpack_from("<12I", data, 0x4B0)))
        if launch["before_ordinal"]:
            dma_ready = launch["fifo_ready_cycle"]
            cstart = launch["cstart_cycle"]
            irq = launch["first_irq_cycle"]
            cpu = header["cpu_hz"]
            events = {}
            if dma_ready:
                events["enable_to_ready"] = (dma_ready - launch["enabled_cycle"]) & 0xffffffff
            if dma_ready and cstart:
                events["ready_to_cstart"] = (cstart - dma_ready) & 0xffffffff
            if cstart and irq:
                events["cstart_to_error_irq"] = (irq - cstart) & 0xffffffff
            for name, cycles in events.items():
                launch[name + "_cycles"] = cycles
                if cpu:
                    launch[name + "_ns"] = cycles * 1e9 / cpu
            if launch["primed_ndtr"]:
                launch["spi_prime_bytes"] = launch["fifo_ready_ndtr"] - launch["primed_ndtr"]
        header["v4"] = launch
    return "11", header, []


PERFORMANCE_STAGES = ("not started", "Supply", "HSI", "Voltage scaling", "Flash", "HSE",
                      "PLL configuration", "PLL lock", "Bus prescalers", "SYSCLK",
                      "Clock verification", "Memory/CPU/FPU", "Cache", "Display", "DMA", "Done")
PERFORMANCE_ERRORS = {
    **DMA_ERRORS, 0x100: "BAD_REVISION", 0x101: "CLOCK_REGISTER", 0x102: "MEMORY_DATA",
    0x103: "CPU_DATA", 0x104: "FPU_DATA", 0x105: "DWT", 0x106: "CACHE_STATE",
    0x107: "DMA_RESULT", 0x108: "EXCEPTION",
}


def decode_performance(data):
    if len(data) != 4096:
        raise ValueError(f"image 12 expects 4096 bytes, got {len(data)}")
    fields = (
        "magic", "version", "size", "stage", "status", "error", "idcode", "reset_flags",
        "target_hz", "cpu_hz", "sysclk_hz", "hclk_hz", "apb1_hz", "apb2_hz", "apb3_hz", "apb4_hz",
        "apb1_timer_hz", "apb2_timer_hz", "spi_hz", "spi_kernel_hz", "vos", "latency",
        "wrhighfreq", "icache", "dcache", "dwt_cycles", "integer_cycles", "integer_result",
        "fpu_cycles", "fpu_bits", "render_cycles", "render_frames", "render_bytes", "frame_checked_mask",
        "first_stage", "first_addr", "first_mask", "first_expected", "first_actual", "exception",
        "entered", "fallback_hsi",
    )
    header = dict(zip(fields, struct.unpack_from("<42I", data)))
    if header["size"] != len(data):
        raise ValueError("invalid image 12 diagnostic size")
    header["error_name"] = PERFORMANCE_ERRORS.get(header["error"], "UNKNOWN")
    for key in ("stage", "first_stage"):
        stage = header[key]
        header[key + "_name"] = PERFORMANCE_STAGES[stage] if stage < len(PERFORMANCE_STAGES) else "unknown"
    header["dev_id"] = header["idcode"] & 0xFFF
    header["rev_id"] = header["idcode"] >> 16
    header["status_name"] = {0: "not started", 1: "running", 2: "software pass", 3: "failed"}.get(
        header["status"], "unknown")
    registers = ("cr", "cfgr", "d1cfgr", "d2cfgr", "d3cfgr", "pllckselr", "pllcfgr",
                 "pll1divr", "pll2divr", "pll3divr", "d2ccip1r", "apb4enr", "ahb2enr", "cifr",
                 "pwr_cr3", "pwr_csr1", "pwr_d3cr", "flash_acr", "syscfg_pwrcr",
                 "ccr", "cpacr", "cfsr", "hfsr", "itcmcr", "dtcmcr", "vtor", "mpu_ctrl")
    for key, offset in (("latest", 168), ("first", 276)):
        header[key] = dict(zip(registers, struct.unpack_from("<27I", data, offset)))
    header["memory"] = []
    memory_fields = ("address", "bytes", "passed", "write_cycles", "read_cycles", "fill_cycles", "copy_cycles")
    cpu = header["cpu_hz"]
    for i, bank in enumerate(("AXI", "DTCM", "ITCM", "SRAM1", "SRAM2", "SRAM3", "SRAM4")):
        sample = dict(zip(memory_fields, struct.unpack_from("<7I", data, 384 + 28 * i)), bank=bank)
        if cpu and sample["passed"]:
            for operation in ("write", "read", "fill", "copy"):
                count = sample["bytes"] * 2 if operation in ("write", "read") else sample["bytes"] // 2
                cycles = sample[operation + "_cycles"]
                if cycles:
                    sample[operation + "_us"] = 1e6 * cycles / cpu
                    sample[operation + "_Bps"] = count * cpu / cycles
        header["memory"].append(sample)
    if cpu:
        for key in ("dwt", "integer", "fpu", "render"):
            header[key + "_ms"] = header[key + "_cycles"] * 1000 / cpu
        if header["render_frames"]:
            header["raw_render_ms_per_frame"] = header["render_ms"] / header["render_frames"]
    dma = data[2048:]
    dma_id = struct.unpack_from("<2I", dma)
    if dma_id == (0x4C444D31, 4):
        _, header["embedded_dma"], _ = decode_display_dma(dma)
    elif dma_id != (0, 0):
        raise ValueError("invalid embedded DMA header")
    return "12", header, []


HIGHSPEED_STAGES = ("not started", "Boot", "Visual", "Integrity", "Raw render", "Transport",
                    "Full pipeline", "Partial updates", "Stress", "Done")
HIGHSPEED_STATUS = {0: "not started", 1: "running", 2: "software target met",
                    3: "failed", 4: "below target"}


def highspeed_metric(data, offset, cpu):
    names = ("elapsed", "render", "clean", "setup", "foreground", "irq", "gaps",
             "count", "payload", "blocks", "failures")
    values = dict(zip(names, struct.unpack_from("<7Q4I", data, offset)))
    count = values["count"]
    if count > 128:
        raise ValueError("invalid stage 13 sample count")
    if not count:
        return values
    samples = sorted(struct.unpack_from(f"<{count}I", data, offset + 72))
    if not cpu or not values["elapsed"] or samples[0] == 0:
        raise ValueError("invalid stage 13 timings")
    # Publication order allows an in-progress dump to contain the next sum
    # before its count is published. Use the committed samples for statistics.
    total = sum(samples)

    def percentile(percent):
        return samples[(count * percent + 99) // 100 - 1] * 1000 / cpu

    seconds = total / cpu
    values.update(min_ms=samples[0] * 1000 / cpu,
                  mean_ms=1000 * seconds / count, max_ms=samples[-1] * 1000 / cpu,
                  p95_ms=percentile(95), p99_ms=percentile(99),
                  updates_per_s=count / seconds, payload_Bps=count * values["payload"] / seconds)
    for name in names[1:7]:
        values[name + "_ms"] = values[name] * 1000 / cpu
    return values


def decode_highspeed(data):
    if len(data) != 8192:
        raise ValueError(f"image 13 expects 8192 bytes, got {len(data)}")
    names = (
        "magic", "version", "size", "stage", "status", "error", "idcode", "reset_flags",
        "cpu", "hclk", "requested_sck", "actual_sck", "kernel", "prescaler", "mux", "cache_flags",
        "pll_m", "pll_n", "pll_p", "pll_q", "pll_r", "pll_vco", "pattern", "in_frame",
        "completed", "failed", "partials", "integrity_0", "integrity_1",
        "hash_before_0", "hash_before_1", "hash_after_0", "hash_after_1",
        "stress_requested", "stress_frames", "stress_partials", "target_met", "last_stage",
        "last_error", "exception", "recovery_attempts", "spi_errors", "sck_speed", "stress_status",
    )
    header = dict(zip(names, struct.unpack_from("<44I", data)))
    if header["size"] != len(data):
        raise ValueError("invalid image 13 diagnostic size")
    header["status_name"] = HIGHSPEED_STATUS.get(header["status"], "unknown")
    static = ("static_case", "static_total", "static_frame", "static_hold_ms")
    header.update(zip(static, struct.unpack_from("<4I", data, 2600)))
    if header["static_total"] and header["status"] == 2:
        header["status_name"] = "static sweep complete"
    header["stress_status_name"] = HIGHSPEED_STATUS.get(header["stress_status"], "unknown")
    stage = header["stage"]
    header["stage_name"] = HIGHSPEED_STAGES[stage] if stage < len(HIGHSPEED_STAGES) else "unknown"
    header["error_name"] = PERFORMANCE_ERRORS.get(header["error"], "unknown")
    header["dev_id"] = header["idcode"] & 0xFFF
    header["rev_id"] = header["idcode"] >> 16
    header["stress_cycles"], = struct.unpack_from("<Q", data, 176)
    if header["stress_cycles"] and header["cpu"]:
        header["stress_seconds"] = header["stress_cycles"] / header["cpu"]
        header["stress_full_fps"] = header["stress_frames"] / header["stress_seconds"]
    detail_names = (
        "version", "target_seconds", "wraps", "interval_max", "bytes", "full_cycles", "partial_cycles",
        "full_min", "full_max", "partial_min", "partial_max", "full_samples", "partial_samples",
        "blocks", "tc_irqs", "dma_faults", "dma_error_irqs", "spi_errors", "recoveries", "failed_frames",
        "integrity_0", "integrity_1", "reserved",
    )
    stress = dict(zip(detail_names, struct.unpack_from("<4I3Q16I", data, 2616)))
    if stress["version"] == 1:
        cpu = header["cpu"]
        if cpu:
            stress["interval_max_ms"] = 1000 * stress["interval_max"] / cpu
            for mode in ("full", "partial"):
                count = stress[mode + "_samples"]
                if count:
                    stress[mode + "_min_ms"] = 1000 * stress[mode + "_min"] / cpu
                    stress[mode + "_max_ms"] = 1000 * stress[mode + "_max"] / cpu
                    stress[mode + "_mean_ms"] = 1000 * stress[mode + "_cycles"] / (cpu * count)
        if header.get("stress_seconds"):
            stress["payload_Bps"] = stress["bytes"] / header["stress_seconds"]
        header["stress_detail"] = stress
    labels = ("raw_render", "transport", "pipeline", "partial")
    header["high_metrics"] = {}
    for i, label in enumerate(labels):
        values = highspeed_metric(data, 264 + 584 * i, header["cpu"])
        if label != "raw_render" and "payload_Bps" in values and header["actual_sck"]:
            values["spi_efficiency_pct"] = values["payload_Bps"] * 800 / header["actual_sck"]
        header["high_metrics"][label] = values
    clock = data[4096:]
    if struct.unpack_from("<I", clock)[0] == 0x50434C32:
        _, header["embedded_performance"], _ = decode_performance(clock)
        dma = header["embedded_performance"].get("embedded_dma")
        if dma:
            header["last_failure_registers"] = dict(zip(
                dma["snapshot"], struct.unpack_from("<20I", data, 184)))
    return "13", header, []


GRAPHICS14_METRICS = (
    "cpu_fill", "dma2d_fill", "cpu_copy", "dma2d_copy",
    "cpu_pfc", "dma2d_pfc", "cpu_blend", "dma2d_blend",
    "cpu_fill_spi", "dma2d_fill_spi", "cpu_copy_spi", "dma2d_copy_spi",
    "cpu_pfc_spi", "dma2d_pfc_spi", "cpu_blend_spi", "dma2d_blend_spi",
    "byte_swap", "full_pipeline", "partial_pipeline", "mixed_pipeline",
    "cache_maintenance", "dma2d_setup", "dma2d_irq",
    "byte_swap_spi", "cache_maintenance_spi", "dma2d_setup_spi", "dma2d_irq_spi",
)


def decode_graphics14(data):
    if len(data) != 4096:
        raise ValueError(f"image 14 expects 4096 bytes, got {len(data)}")
    keys = (
        "magic", "version", "size", "stage", "status", "error", "idcode", "cpu",
        "sck", "frame_base_0", "frame_base_1", "spi_blocks", "spi_faults", "frames", "partials", "concurrent",
        "dma_jobs", "dma_errors", "dma_irqs", "dma_timeouts", "dma_recoveries", "swap_ok", "comparison_errors",
        "asset_ok", "target_met", "fallback", "guards", "first_mismatch", "expected", "actual", "mode", "sample",
    )
    header = dict(zip(keys, struct.unpack_from("<32I", data)))
    if header["size"] != len(data):
        raise ValueError("invalid Stage 14 size")
    fault = ("cr", "isr", "fg", "bg", "out", "opfccr", "nlr")
    header["dma2d_fault"] = dict(zip(fault, struct.unpack_from("<7I", data, 128)))
    header["graphics_metrics"] = {}
    cpu = header["cpu"]
    for i, name in enumerate(GRAPHICS14_METRICS):
        offset = 156 + i * 112
        pixels, size, count, errors = struct.unpack_from("<4I", data, offset)
        if count > 24:
            raise ValueError("invalid Stage 14 sample count")
        row = dict(count=count, errors=errors, pixels=pixels, bytes=size)
        if count and cpu:
            samples = sorted(struct.unpack_from(f"<{count}I", data, offset + 16))
            total = sum(samples)
            if total:
                seconds = total / cpu
                row.update(cycles=total, mean_cycles=total / count,
                           min_ms=samples[0] * 1000 / cpu, max_ms=samples[-1] * 1000 / cpu,
                           mean_ms=seconds * 1000 / count,
                           p95_ms=samples[(95 * count + 99) // 100 - 1] * 1000 / cpu,
                           p99_ms=samples[(99 * count + 99) // 100 - 1] * 1000 / cpu,
                           pixels_per_s=pixels / seconds, bytes_per_s=size / seconds,
                           operations_per_s=count / seconds)
        header["graphics_metrics"][name] = row
    header["frame_integrity"], header["format_checks"] = struct.unpack_from("<2I", data, 3180)
    return "14", header, []


def timing_values(data, offset, core_hz, payload_bytes):
    count, last, minimum, maximum, total = struct.unpack_from("<4IQ", data, offset)
    if count == 0:
        return {"count": 0}
    if not core_hz or not 0 < minimum <= last <= maximum or not count * minimum <= total <= count * maximum:
        raise ValueError("invalid timing counters")
    mean_s = total / (count * core_hz)
    return {
        "count": count, "last_ms": last * 1000 / core_hz,
        "min_ms": minimum * 1000 / core_hz, "max_ms": maximum * 1000 / core_hz,
        "mean_ms": mean_s * 1000, "payload_Bps": payload_bytes / mean_s,
        "updates_per_s": 1 / mean_s,
    }


def decode_hardware_spi(data):
    if len(data) != 912:
        raise ValueError(f"image 10 expects 912 bytes, got {len(data)}")
    fields = (
        "magic", "version", "current_stage", "requested_hz", "actual_hz", "kernel_hz",
        "prescaler", "error", "core_hz", "flags", "transactions", "tx_bytes", "full_frames",
        "rect_updates", "completed_sweeps", "pattern", "inversion", "completed_reads",
        "enabled_rates", "pattern_index",
    )
    header = dict(zip(fields, struct.unpack_from("<20I", data)))
    if header["completed_reads"] > 32 or header["enabled_rates"] not in (4, 6):
        raise ValueError("invalid display SPI counters")
    snapshot_fields = (
        "phase", "sr", "cr1", "cr2", "cfg1", "cfg2", "rcc_cr", "pllckselr",
        "pllcfgr", "pll1divr", "spi123sel", "apb2enr", "chunk_requested",
        "chunk_enqueued", "gpioa_idr", "gpiob_idr",
    )
    header["snapshot"] = dict(zip(snapshot_fields, struct.unpack_from("<16I", data, 80)))
    header["rates"] = []
    for index in range(6):
        offset = 528 + index * 64
        requested, kernel, prescaler, actual = struct.unpack_from("<4I", data, offset)
        header["rates"].append({
            "requested_hz": requested, "kernel_hz": kernel, "prescaler": prescaler,
            "actual_hz": actual,
            "full": timing_values(data, offset + 16, header["core_hz"], FRAME_BYTES),
            "rect": timing_values(data, offset + 40, header["core_hz"], RECT_BYTES),
        })

    records = []
    for index in range(header["completed_reads"]):
        offset = 144 + index * SAMPLE_SIZE
        raw = data[offset:offset + SAMPLE_SIZE]
        command = READS_ST[index % 8]
        size = REPLY_LENGTHS.get(command, 1)
        dummy = int(command in (0x04, 0x09))
        records.append({
            "family": "ST7789V", "phase": ("reset", "configured")[index // 16],
            "pull": "none", "repeat": (index // 8) % 2 + 1, "command": command,
            "sdo": raw[:size], "sda": raw[4:4 + size], "dummy_bits": dummy,
            "dummy_sdo": raw[8] if dummy else None, "dummy_sda": raw[9] if dummy else None,
            "trailing": raw[10], "idle": raw[11],
        })
    return "10", header, records


INPUT15_BUTTONS = ("UP", "DOWN", "LEFT", "RIGHT", "A", "B", "START", "SELECT", "L", "R")
INPUT15_ARRAYS = (
    "press_count", "release_count", "hold_count", "repeat_count", "max_hold_ms",
    "raw_transition_count", "debounce_rejected_count",
)


def decode_input15(data):
    if len(data) != 1024:
        raise ValueError(f"image 15 expects 1024 bytes, got {len(data)}")
    keys = (
        "magic", "version", "size", "stage", "status", "error", "cpu", "spi_hz",
        "raw_mask", "stable_mask", "tested_buttons_mask", "pressed_mask", "released_mask", "held_mask",
        "noisy_mask", "combinations", "rgb_tested_mask", "rgb_confirmed_mask", "rgb_current_state",
        "rgb_mode", "rgb_active_low", "last_event", "last_timestamp", "last_held_ms",
        "max_simultaneous_buttons", "queue_high_watermark", "queue_overflows", "dropped_events",
        "polling_count", "polling_max_interval", "polling_mean_cycles", "polling_missed", "debounce_max_ms",
        "graphics_errors", "dma2d_errors", "spi_errors", "frames", "full_frames", "full_pipeline_fps_milli",
        "dirty_presents", "full_mean_cycles", "gpio_mean_cycles", "debounce_mean_cycles", "event_mean_cycles",
        "enqueue_mean_cycles", "dequeue_mean_cycles", "rgb_mean_cycles", "polling_hz_milli",
    )
    header = dict(zip(keys, struct.unpack_from("<48I", data)))
    if header["size"] != len(data):
        raise ValueError("invalid Stage 15 size")
    for i, key in enumerate(INPUT15_ARRAYS):
        header[key] = struct.unpack_from("<10I", data, 192 + 40 * i)
    snapshot = ("exception", "cyccnt", "ahb4enr", "pc_idr", "pc_moder", "pb_idr", "pb_moder",
                "pe_odr", "spi_sr", "dma_lisr", "dma2d_isr", "spi_job_state")
    header["first_error_snapshot"] = dict(zip(snapshot, struct.unpack_from("<12I", data, 472)))
    header["frame_integrity"], header["syscfg_pmcr"] = struct.unpack_from("<2I", data, 520)
    return "15", header, []


def decode(data):
    if len(data) < 8:
        raise ValueError("missing diagnostic header")
    magic, version = struct.unpack_from("<2I", data)
    if version != 1 and (magic != 0x4C444D31 or version not in (2, 3, 4)):
        raise ValueError(f"unsupported layout version {version}")
    if magic == 0x494E5035:
        return decode_input15(data)
    if magic == 0x47584634:
        return decode_graphics14(data)
    if magic == 0x48535031:
        return decode_highspeed(data)
    if magic == 0x50434C32:
        return decode_performance(data)
    if magic == 0x4C535031:
        return decode_hardware_spi(data)
    if magic == 0x4C444D31:
        return decode_display_dma(data)

    if magic == 0x4C494431:
        fields = (
            "magic", "version", "flags", "state", "completed_samples",
            "total_samples", "current_index", "sample_size",
        )
        layout = [("ST7789V", READS_07)]
        phases = ("reset", "sleep-out", "configured")
        pulls = ("up", "down")
        image = "07"
    elif magic == 0x4C435339:
        fields = (
            "magic", "version", "current_stage", "completed_cycles", "error",
            "controller", "completed_samples", "total_samples", "transactions",
            "tx_bytes", "full_frames", "gpioa_moder", "gpioa_odr", "gpioa_idr",
            "gpiob_moder", "gpiob_odr", "gpiob_idr", "signature_mask",
            "readback_mask", "profile_mask", "pattern",
        )
        layout = [("ST7789V", READS_ST), ("ILI9341", READS_ILI)]
        phases = ("reset", "configured")
        pulls = ("none", "up", "down")
        image = "09"
    else:
        raise ValueError(f"unknown diagnostic magic 0x{magic:08x}")

    offset = len(fields) * 4
    expected = sum(len(commands) for _, commands in layout) * len(phases) * len(pulls) * 2
    if len(data) != offset + expected * SAMPLE_SIZE:
        raise ValueError(f"image {image} expects {offset + expected * SAMPLE_SIZE} bytes, got {len(data)}")

    header = dict(zip(fields, struct.unpack_from(f"<{len(fields)}I", data)))
    if header["total_samples"] != expected or header["completed_samples"] > expected:
        raise ValueError("invalid sample counters")
    if header.get("sample_size", SAMPLE_SIZE) != SAMPLE_SIZE:
        raise ValueError("invalid sample size")

    records = []
    for family, commands in layout:
        for phase in phases:
            for pull in pulls:
                for repeat in (1, 2):
                    for command in commands:
                        if len(records) == header["completed_samples"]:
                            return image, header, records
                        raw = data[offset:offset + SAMPLE_SIZE]
                        offset += SAMPLE_SIZE
                        size = REPLY_LENGTHS.get(command, 1)
                        if image == "07":
                            dummy_sdo = raw[8] if raw[8] == 0xFF else raw[8] & 1
                            dummy_sda = raw[8] if raw[8] == 0xFF else (raw[8] >> 1) & 1
                            trailing, idle = raw[10], raw[9]
                        else:
                            dummy_sdo, dummy_sda, trailing, idle = raw[8:12]
                        dummy_bits = 8 if command == 0xD3 else int(command in (0x04, 0x09))
                        records.append({
                            "family": family, "phase": phase, "pull": pull,
                            "repeat": repeat, "command": command, "sdo": raw[:size],
                            "sda": raw[4:4 + size], "dummy_bits": dummy_bits,
                            "dummy_sdo": dummy_sdo if dummy_bits else None,
                            "dummy_sda": dummy_sda if dummy_bits else None,
                            "trailing": trailing if trailing != 0xFF else None,
                            "idle": idle,
                        })
    return image, header, records


def reply_kind(value):
    if not any(value):
        return "all 00"
    if all(byte == 255 for byte in value):
        return "all FF"
    return "other"


def print_report(image, header, records, detail):
    print(f"Image {image}")
    for name, value in header.items():
        if name in ("snapshot", "rates", "dma_rates", "early", "decoded_registers", "v4",
                    "latest", "first", "memory", "embedded_dma", "embedded_performance",
                    "high_metrics", "last_failure_registers", "stress_detail", "graphics_metrics", "dma2d_fault",
                    "first_error_snapshot", *INPUT15_ARRAYS):
            continue
        in_hex = ("magic", "flags", "current_index", "error", "syscfg_pmcr")
        use_hex = (name in in_hex or name in ("idcode", "dev_id", "rev_id", "reset_flags", "first_addr",
                                             "first_expected", "first_actual", "fpu_bits", "integer_result")
                   or name.startswith(("gpio", "hash_")) or name.endswith("_mask"))
        print(f"{name}={value:#010x}" if use_hex else f"{name}={value}")

    if image == "10":
        print("snapshot " + " ".join(f"{name}={value:#010x}" for name, value in header["snapshot"].items()))
        for rate in header["rates"]:
            print(f"SCK requested={rate['requested_hz']} Hz, nominal={rate['actual_hz']} Hz, "
                  f"PLL1Q={rate['kernel_hz']} Hz, divisor={rate['prescaler']}")
            for kind in ("full", "rect"):
                values = rate[kind]
                if values["count"]:
                    print(f"  {kind} n={values['count']} last={values['last_ms']:.3f} ms "
                          f"min/avg/max={values['min_ms']:.3f}/{values['mean_ms']:.3f}/"
                          f"{values['max_ms']:.3f} ms payload={values['payload_Bps']:.0f} B/s "
                          f"updates/s={values['updates_per_s']:.3f}")

    if image == "11":
        print("snapshot " + " ".join(f"{name}={value:#010x}" for name, value in header["snapshot"].items()))
        for name, fields in header["decoded_registers"].items():
            print(f"  {name}: " + " ".join(f"{key}={value}" for key, value in fields.items()))
        if "early" in header:
            early = header["early"]
            print(f"early stage={early['stage']} ({early['stage_name']}), entered={early['entered']:#06x}")
            for name in ("first", "last"):
                failure = early[name]
                if failure["error"]:
                    print(f"{name} failure={failure['error']:#04x} {failure['error_name']}, "
                          f"early={failure['early_stage']} ({failure['stage_name']}), "
                          f"rate_stage={failure['rate_stage']}, reg={failure['address']:#010x} "
                          f"mask={failure['mask']:#010x} expected={failure['expected']:#010x} "
                          f"actual={failure['actual']:#010x}")
            print("early registers " + " ".join(f"{name}={value:#010x}" for name, value in early.items()
                                                if name not in ("stage", "stage_name", "entered", "first", "last")))
            if "dbgmcu_idcode" in early:
                revision = (early["dbgmcu_idcode"] >> 16) & 0xFFFF
                marking = {0x1003: "Y/W", 0x2001: "X", 0x2003: "V", 0x2007: "T/4/5/6"}.get(
                    revision, "unknown")
                print(f"DEV_ID={early['dbgmcu_idcode'] & 0xFFF:#05x}, REV_ID={revision:#06x} ({marking})")
                if header["scenario"] == 4:
                    print(f"DMA probe={header['pattern']} bytes, completed={early['probes_completed']}/3")
        if "v4" in header:
            trace = header["v4"]
            hexadecimal = ("frame_base_", "hash_", "checksums_", "fifo_ready_fcr",
                           "completed_spi_sr", "completed_dma_flags")
            for name, value in trace.items():
                if name in ("before_launch", "before_decoded"):
                    continue
                print(f"{name}={value:#010x}" if name.startswith(hexadecimal) or "cfgr" in name
                      or name.endswith("d2ccip1r") else f"{name}={value}")
            if trace["before_ordinal"]:
                print("before launch " + " ".join(f"{name}={value:#010x}"
                                                  for name, value in trace["before_launch"].items()))
                for name, fields in trace["before_decoded"].items():
                    print(f"  {name}: " + " ".join(f"{key}={value}" for key, value in fields.items()))
        for mode in header["dma_rates"]:
            if not mode["sck_hz"]:
                continue
            label = "strips" if mode["mode"] else "full"
            print(f"SCK={mode['sck_hz']} Hz nominal, {label}: "
                  f"DMA blocks={mode['blocks']}, errors={mode['errors']}")
            for kind in ("transport", "pipeline", "rect"):
                if kind not in mode:
                    continue
                result = mode[kind]
                suffix = (f", efficiency={result['spi_efficiency_pct']:.2f}%"
                          if kind == "transport" else "")
                print(f"  {kind}: mean={result['mean_ms']:.3f} ms, "
                      f"payload={result['payload_Bps']:.0f} B/s, "
                      f"updates/s={result['updates_per_s']:.3f}{suffix}")
            if "generation_ms_per_frame_equivalent" in mode:
                print(f"  render mean per frame equivalent={mode['generation_ms_per_frame_equivalent']:.3f} ms")
            if header["cpu_hz"]:
                print(f"  instrumented foreground work={mode['foreground_work_ms']:.3f} ms; "
                      "totals: " + ", ".join(
                    f"{key}={mode[key + '_ms_total']:.3f} ms"
                    for key in ("generation", "wait", "service", "irq")))

    if image == "12":
        for key in ("latest", "first"):
            print(key + " registers " + " ".join(f"{name}={value:#010x}" for name, value in header[key].items()))
        for bank in header["memory"]:
            print(f"{bank['bank']} scratch={bank['address']:#010x} bytes={bank['bytes']} passed={bank['passed']}")
            for operation in ("write", "read", "fill", "copy"):
                key = operation + "_us"
                if key in bank:
                    print(f"  {operation}: {bank[operation + '_cycles']} cycles, "
                          f"{bank[key]:.2f} us, {bank[operation + '_Bps']:.0f} B/s")
        if "embedded_dma" in header:
            print("Embedded Stage 12 DMA results")
            print_report("11", header["embedded_dma"], [], detail)

    if image == "13":
        for label, values in header["high_metrics"].items():
            print(f"{label}: count={values['count']} blocks={values['blocks']} failures={values['failures']}")
            if "mean_ms" not in values:
                continue
            print("  " + ", ".join(f"{k}={values[k]:.3f}" for k in
                                   ("min_ms", "mean_ms", "max_ms", "p95_ms", "p99_ms", "updates_per_s")))
            if "spi_efficiency_pct" in values:
                print(f"  payload={values['payload_Bps']:.0f} B/s "
                      f"efficiency={values['spi_efficiency_pct']:.2f}%")
            print("  total ms " + ", ".join(f"{k}={values[k + '_ms']:.3f}" for k in
                                           ("render", "clean", "setup", "foreground", "irq", "gaps")))
        if "stress_detail" in header:
            print("Stress-only counters")
            for key, value in header["stress_detail"].items():
                if key == "reserved":
                    continue
                suffix = f"{value:.3f}" if isinstance(value, float) else str(value)
                print(f"  {key}={suffix}")
        if header["error"] and "last_failure_registers" in header:
            registers = header["last_failure_registers"]
            print("last failure " + " ".join(f"{key}={value:#010x}" for key, value in registers.items()))
            for name, fields in dma_spi_registers(registers).items():
                print(f"  {name}: " + " ".join(f"{key}={value}" for key, value in fields.items()))
        if "embedded_performance" in header:
            print("Embedded Stage 13 clocks, memory and DMA")
            print_report("12", header["embedded_performance"], [], detail)

    if image == "14":
        print("DMA2D failure snapshot " + " ".join(f"{key}={value:#010x}"
                                                  for key, value in header["dma2d_fault"].items()))
        for name, result in header["graphics_metrics"].items():
            print(f"{name}: samples={result['count']} errors={result['errors']}")
            if "mean_ms" in result:
                print("  " + ", ".join(f"{key}={value:.3f}" for key, value in result.items()
                                       if key.endswith(("_ms", "_per_s")) or key.endswith("cycles")))

    if image == "15":
        event = header["last_event"]
        event_types = ("PRESS", "RELEASE", "HOLD", "REPEAT")
        button, kind = event & 255, event >> 8
        if event != 0xFFFFFFFF and button < len(INPUT15_BUTTONS) and kind < len(event_types):
            print(f"last {event_types[kind]} {INPUT15_BUTTONS[button]} at {header['last_timestamp']} ms, "
                  f"held {header['last_held_ms']} ms")
        hz = header["polling_hz_milli"] / 1000
        print(f"polling_hz={hz:.3f} full_pipeline_fps={header['full_pipeline_fps_milli'] / 1000:.3f}")
        if header["cpu"]:
            maximum_us = header["polling_max_interval"] * 1e6 / header["cpu"]
            overhead = header["polling_mean_cycles"] * hz * 100 / header["cpu"]
            print(f"polling_max_us={maximum_us:.3f} input_rgb_cpu_percent={overhead:.3f}")
        print("button press release hold repeat max_hold_ms raw_edges rejected")
        for i, name in enumerate(INPUT15_BUTTONS):
            print(name, *(header[key][i] for key in INPUT15_ARRAYS))
        if header["error"]:
            print("first failure " + " ".join(f"{key}={value:#010x}"
                                              for key, value in header["first_error_snapshot"].items()))

    for line in ("sdo", "sda"):
        groups = {}
        for row in records:
            group = groups.setdefault((row["family"], row["pull"]), Counter())
            group[reply_kind(row[line])] += 1
        for (family, pull), counts in groups.items():
            print(f"{family} {line.upper()} pull={pull}: "
                  f"00={counts['all 00']}, FF={counts['all FF']}, other={counts['other']}")

    for row in records:
        if detail or any(reply_kind(row[line]) == "other" for line in ("sdo", "sda")):
            print(f"{row['family']} {row['phase']} pull={row['pull']} #{row['repeat']} "
                  f"cmd={row['command']:02X} PA6={row['sdo'].hex(' ').upper()} "
                  f"PA7={row['sda'].hex(' ').upper()} dummy={row['dummy_bits']}:"
                  f"{row['dummy_sdo']}/{row['dummy_sda']} "
                  f"idle={row['idle']} trailing={row['trailing']}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path)
    parser.add_argument("--all", action="store_true", help="print every completed sample")
    args = parser.parse_args()
    try:
        print_report(*decode(args.dump.read_bytes()), args.all)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")


if __name__ == "__main__":
    main()
