"""TMC2209 register fields, for the driver register view (like Klipper's DUMP_TMC).

Register addresses and field masks are Klipper's: klippy/extras/tmc2208.py and
tmc2209.py at commit e6c3e65 (GPLv3, Kevin O'Connor; this repository is GPLv3
too), which follow the TMC2209 datasheet's register map. The readable list is
the one the firmware's `driver_reg` command accepts: Klipper's ReadRegisters
of the TMC2208 plus SG_RESULT of the TMC2209.
"""
from __future__ import annotations

READABLE = {  # name: address
    "GCONF": 0x00, "GSTAT": 0x01, "IFCNT": 0x02, "OTP_READ": 0x05, "IOIN": 0x06,
    "FACTORY_CONF": 0x07, "TSTEP": 0x12, "SG_RESULT": 0x41, "MSCNT": 0x6A,
    "MSCURACT": 0x6B, "CHOPCONF": 0x6C, "DRV_STATUS": 0x6F, "PWMCONF": 0x70,
    "PWM_SCALE": 0x71, "PWM_AUTO": 0x72,
}

FIELDS = {
    "GCONF": {"i_scale_analog": 0x01, "internal_rsense": 0x01 << 1, "en_spreadcycle": 0x01 << 2,
              "shaft": 0x01 << 3, "index_otpw": 0x01 << 4, "index_step": 0x01 << 5,
              "pdn_disable": 0x01 << 6, "mstep_reg_select": 0x01 << 7, "multistep_filt": 0x01 << 8,
              "test_mode": 0x01 << 9},
    "GSTAT": {"reset": 0x01, "drv_err": 0x01 << 1, "uv_cp": 0x01 << 2},
    "IFCNT": {"ifcnt": 0xFF},
    "OTP_READ": {"otp_fclktrim": 0x1F, "otp_ottrim": 0x01 << 5, "otp_internalrsense": 0x01 << 6,
                 "otp_tbl": 0x01 << 7, "otp_pwm_grad": 0x0F << 8, "otp_pwm_autograd": 0x01 << 12,
                 "otp_tpwmthrs": 0x07 << 13, "otp_pwm_ofs": 0x01 << 16, "otp_pwm_reg": 0x01 << 17,
                 "otp_pwm_freq": 0x01 << 18, "otp_iholddelay": 0x03 << 19, "otp_ihold": 0x03 << 21,
                 "otp_en_spreadcycle": 0x01 << 23},
    "IOIN": {"enn": 0x01, "ms1": 0x01 << 2, "ms2": 0x01 << 3, "diag": 0x01 << 4, "pdn_uart": 0x01 << 6,
             "step": 0x01 << 7, "spread_en": 0x01 << 8, "dir": 0x01 << 9, "version": 0xFF << 24},
    "FACTORY_CONF": {"fclktrim": 0x1F, "ottrim": 0x03 << 8},
    "TSTEP": {"tstep": 0xFFFFF},
    "SG_RESULT": {"sg_result": 0x3FF},
    "MSCNT": {"mscnt": 0x3FF},
    "MSCURACT": {"cur_a": 0x1FF, "cur_b": 0x1FF << 16},
    "CHOPCONF": {"toff": 0x0F, "hstrt": 0x07 << 4, "hend": 0x0F << 7, "tbl": 0x03 << 15,
                 "vsense": 0x01 << 17, "mres": 0x0F << 24, "intpol": 0x01 << 28, "dedge": 0x01 << 29,
                 "diss2g": 0x01 << 30, "diss2vs": 0x01 << 31},
    "DRV_STATUS": {"otpw": 0x01, "ot": 0x01 << 1, "s2ga": 0x01 << 2, "s2gb": 0x01 << 3,
                   "s2vsa": 0x01 << 4, "s2vsb": 0x01 << 5, "ola": 0x01 << 6, "olb": 0x01 << 7,
                   "t120": 0x01 << 8, "t143": 0x01 << 9, "t150": 0x01 << 10, "t157": 0x01 << 11,
                   "cs_actual": 0x1F << 16, "stealth": 0x01 << 30, "stst": 0x01 << 31},
    "PWMCONF": {"pwm_ofs": 0xFF, "pwm_grad": 0xFF << 8, "pwm_freq": 0x03 << 16,
                "pwm_autoscale": 0x01 << 18, "pwm_autograd": 0x01 << 19, "freewheel": 0x03 << 20,
                "pwm_reg": 0x0F << 24, "pwm_lim": 0x0F << 28},
    "PWM_SCALE": {"pwm_scale_sum": 0xFF, "pwm_scale_auto": 0x1FF << 16},
    "PWM_AUTO": {"pwm_ofs_auto": 0xFF, "pwm_grad_auto": 0xFF << 16},
}

SIGNED = {"cur_a", "cur_b", "pwm_scale_auto"}

NAME_OF = {a: n for n, a in READABLE.items()}


def field(name: str, mask: int, value: int) -> int:
    shift = (mask & -mask).bit_length() - 1
    v = (value & mask) >> shift
    if name in SIGNED:
        width = (mask >> shift).bit_length()
        if v & (1 << (width - 1)):
            v -= 1 << width
    return v


def fields(reg: str, value: int) -> list[tuple[str, int]]:
    """Every field of a register, lowest bit first."""
    return [(n, field(n, m, value)) for n, m in sorted(FIELDS.get(reg, {}).items(), key=lambda x: x[1])]


def pretty(reg: str, value: int) -> str:
    """One line as Klipper's DUMP_TMC prints it: the fields that are not 0."""
    shown = "".join(f" {n}={v}" for n, v in fields(reg, value) if v != 0)
    return f"{reg + ':':<14}{value:08x}{shown}"
