import pygame
import time, sys
import serial
import cv2
from smbus2 import SMBus
from picamera2 import Picamera2
import numpy as np
try:
    import RPi.GPIO as GPIO
except ImportError:
    GPIO = None

# -------- SETTINGS --------
I2C_BUS = 1
LIDAR_I2C_ADDRESS = 0x10
LIDAR_DISTANCE_REGISTER = 0x00
STOP_DISTANCE_M = 1.0
THERMAL_CAMERA_DEVICE = 0

# Fire-classification inputs (physical Raspberry Pi header pin numbers).
# The three inputs form the bit pattern Out1 Out2 Out3, with Out1 as MSB.
FIRE_OUT1_PIN = 11
FIRE_OUT2_PIN = 13
FIRE_OUT3_PIN = 15
FIRE_CLASS_NAMES = {
    0b000: "No Power/Inactive",
    0b001: "Warmup/Sensor Prepping",
    0b010: "Active, no fire detected",
    0b011: "Class A",
    0b100: "Class B",
    0b101: "Class C",
    0b110: "Class D",
    0b111: "Class K",
}

# ---- VEHICLE STATE ------
lidar_bus = None
emergency_stop = False
current_distance_m = None
current_direction = None
thermal_status_surface = None
fire_status_surface = None
servo_status_surface = None

speeds = [20, 30, 40, 50, 60, 70, 80, 90, 100]
speed_index = 3
speed = speeds[speed_index]

# ---- STM32 UART COMMAND STATE ----
#
# STM32 packet format (16 bytes):
#   AA 55 | brake_en steering_en accelerator_en |
#   brake_pwm steering_pwm accelerator_pwm |
#   servo_0 servo_1 servo_2 servo_3 servo_4 servo_5 gpio | checksum
#
# Motor commands use 100 as neutral, 101..200 for one direction, and
# 0..99 for the opposite direction.
STM32_PORT = "/dev/serial0"
STM32_BAUD = 9600
STM_PACKET_PERIOD_S = 0.05        # or 20 Hz

stm_brake_enable = 0
stm_steering_enable = 0
stm_accelerator_enable = 0
stm_brake_pwm = 100
stm_steering_pwm = 100
stm_accelerator_pwm = 100
stm_solenoid_enable = 0
stm_servo_commands = [0, 0, 0, 0, 0, 0]
last_stm_packet = 0.0

# Servo command values used by the STM32
SERVO_LEFT = 106
SERVO_RIGHT = 108
SERVO_UP = 105
SERVO_DOWN = 107

# False at startup: i/j/k/l control the water/hose pan/tilt servos.
# Press o to switch between water/hose and extinguisher control.
servo_set_control = 0
held_servo_keys = set()
SERVO_SET_NAMES = ("Extinguisher", "Water/Hose", "Misc")

# ---- LIDAR COMMANDS ------
"""Read the TF-Luna distance register over I2C and return distance in meters."""
def read_lidar_dist():
    if lidar_bus is None:
        return None
    try:
        distance_bytes = lidar_bus.read_i2c_block_data(
            LIDAR_I2C_ADDRESS,
            LIDAR_DISTANCE_REGISTER,
            2,
        )
        distance_cm = distance_bytes[0] | (distance_bytes[1] << 8)
        return distance_cm / 100.0
    except OSError as exc:
        print(f"LiDAR I2C read error: {exc}")
        return None

"""Update the latest measurement and brake immediately for a near obstacle."""
def process_lidar():
    global current_distance_m, emergency_stop, current_direction
    distance_m = read_lidar_dist()
    if distance_m is None:
        return

    current_distance_m = distance_m
    if current_distance_m <= STOP_DISTANCE_M and current_direction == "backward":
        emergency_stop = True
        key_stop(True)
    elif current_distance_m > STOP_DISTANCE_M:
        emergency_stop = False
        key_stop(False)

def setup_fire_inputs():
    """Configure the three fire-classification inputs."""
    if GPIO is None:
        print("RPi.GPIO is unavailable; fire classification disabled")
        return False

    GPIO.setmode(GPIO.BOARD)
    GPIO.setup(FIRE_OUT1_PIN, GPIO.IN, pull_up_down=GPIO.PUD_DOWN)
    GPIO.setup(FIRE_OUT2_PIN, GPIO.IN, pull_up_down=GPIO.PUD_DOWN)
    GPIO.setup(FIRE_OUT3_PIN, GPIO.IN, pull_up_down=GPIO.PUD_DOWN)
    return True

def read_fire_class():
    """Read Out1-Out3 and return the fire class."""
    if GPIO is None:
        return None, "Fire inputs unavailable"

    out1 = int(GPIO.input(FIRE_OUT1_PIN))
    out2 = int(GPIO.input(FIRE_OUT2_PIN))
    out3 = int(GPIO.input(FIRE_OUT3_PIN))
    bit_pattern = (out1 << 2) | (out2 << 1) | out3
    return bit_pattern, FIRE_CLASS_NAMES[bit_pattern]

try:
    stm32 = serial.Serial(STM32_PORT, STM32_BAUD, timeout=0, write_timeout=0.1)
    print("STM32 serial connected:", STM32_PORT)
except (serial.SerialException, OSError) as exc:
    stm32 = None
    print("STM32 UART not connected; vehicle commands disabled:", exc)

def send_stm32_packet():
    """Transmit one complete command packet accepted by the STM32."""
    global stm32
    if stm32 is None:
        return False

    packet = bytearray((
        0xAA, 0x55,
        stm_brake_enable,
        stm_steering_enable,
        stm_accelerator_enable,
        stm_brake_pwm,
        stm_steering_pwm,
        stm_accelerator_pwm,
        *stm_servo_commands,
        stm_solenoid_enable,
        0,
    ))
    packet[15] = sum(packet[2:15]) & 0xFF
    #print(list(packet))

    try:
        stm32.write(packet)
        return True
    except (serial.SerialException, OSError) as exc:
        print("STM32 serial error:", exc)
        try:
            stm32.close()
        except Exception:
            pass
        stm32 = None
        return False

pygame.init()
pygame.font.init()

# Initialize the PiCamera2
picam2 = Picamera2()
config = picam2.create_still_configuration(main={"size": (640, 480)})
picam2.configure(config)
picam2.start()

def capture_hottest_region():
    """Capture one TC001 frame and return the hottest point as (x, y) in [0, 1]."""
    thermal_camera = cv2.VideoCapture(THERMAL_CAMERA_DEVICE, cv2.CAP_V4L2)
    thermal_camera.set(cv2.CAP_PROP_CONVERT_RGB, 0)
    thermal_camera.set(cv2.CAP_PROP_FRAME_WIDTH, 256)
    thermal_camera.set(cv2.CAP_PROP_FRAME_HEIGHT, 384)

    try:
        ret, frame = thermal_camera.read()
        if not ret or frame is None:
            raise RuntimeError("Could not capture a frame from the TC001")

        frame = np.asarray(frame).reshape((2, 192, 256, 2))
        raw_temperature = frame[1].astype(np.uint16)
        raw_temperature = (
            raw_temperature[:, :, 0]
            | (raw_temperature[:, :, 1] << 8)
        )
        temperature_c = raw_temperature / 64.0 - 273.15

        hottest_y, hottest_x = np.unravel_index(
            np.argmax(temperature_c), temperature_c.shape
        )
        x = hottest_x / (temperature_c.shape[1] - 1)
        y = hottest_y / (temperature_c.shape[0] - 1)
        #print(
        #    f"TC001 hottest region: ({x:.3f}, {y:.3f}) "
        #    f"at {temperature_c[hottest_y, hottest_x]:.1f} C"
        #)
        return x, y, temperature_c[hottest_y, hottest_x]
    finally:
        thermal_camera.release()

img_array = picam2.capture_array()
X, Y = img_array.shape[1], img_array.shape[0]
screen = pygame.display.set_mode((X, Y))
pygame.display.set_caption("UGV GUI")

White = (255, 255, 255)
Green = (0, 255, 0)
Red = (255, 0, 0)

f1 = pygame.font.SysFont(None, 32)
thermal_status_surface = f1.render("TC001: press n to capture", True, White)
fire_status_surface = f1.render("Fire: reading inputs...", True, White)
servo_status_surface = f1.render(
    f"Servo set: {SERVO_SET_NAMES[servo_set_control]}", True, White
)
t1 = f1.render('UGV-GUI', True, White, None)
t1Rect = t1.get_rect()
tcRect = thermal_status_surface.get_rect()
fireRect = fire_status_surface.get_rect()
servoRect = servo_status_surface.get_rect()
t1Rect.center = (570, Y // 18)
tcRect.center = (150, Y // 18)
fireRect.center = (350, Y // 18)
servoRect.center = (X - 150, Y - 20)

f2 = pygame.font.SysFont(None, 32)
t2 = f2.render('Forward', True, White, None)
t3 = f2.render('Stop', True, White, None)
t4 = f2.render('Left', True, White, None)
t5 = f2.render('Right', True, White, None)
t6 = f2.render('Backward', True, White, None)
t2Rect = t2.get_rect()
t3Rect = t3.get_rect()
t4Rect = t4.get_rect()
t5Rect = t5.get_rect()
t6Rect = t6.get_rect()
t2Rect.center = (X // 10, 340)
t3Rect.center = (X // 10, 400)
t4Rect.center = (X // 10, 430)
t5Rect.center = (X // 10, 460)
t6Rect.center = (X // 10, 370)

# ---- INPUT COMMANDS ----

def key_forward(forward):
    global t2, t2Rect, current_direction
    global stm_brake_enable, stm_brake_pwm
    global stm_accelerator_enable, stm_accelerator_pwm
    if forward:
        fw1 = Green
        current_direction = "forward"
        stm_brake_enable = 0
        stm_brake_pwm = 100
        stm_accelerator_enable = 1
        stm_accelerator_pwm = min(200, 100 + speed)
    else:
        fw1 = None
        current_direction = None
        stm_accelerator_enable = 0
        stm_accelerator_pwm = 100

    t2 = f2.render('Forward', True, White, fw1)
    t2Rect = t2.get_rect()
    t2Rect.center = (X // 10, 340)

def key_backward(backward):
    global t6, t6Rect, emergency_stop, current_direction
    global stm_brake_enable, stm_brake_pwm
    global stm_accelerator_enable, stm_accelerator_pwm
    if backward and emergency_stop == False:
        bw1 = Red
        current_direction = "backward"
        stm_brake_enable = 0
        stm_brake_pwm = 100
        stm_accelerator_enable = 1
        stm_accelerator_pwm = max(0, 100 - speed)
    else:
        bw1 = None
        current_direction = None
        stm_accelerator_enable = 0
        stm_accelerator_pwm = 100

    t6 = f2.render('Backward', True, White, bw1)
    t6Rect = t6.get_rect()
    t6Rect.center = (X // 10, 370)

def key_stop(stop):
    global t3, t3Rect, current_direction
    global stm_brake_enable, stm_brake_pwm
    global stm_accelerator_enable, stm_accelerator_pwm
    if stop:
        current_direction = None
        s1 = Red
        stm_accelerator_enable = 0
        stm_accelerator_pwm = 100
        stm_brake_enable = 1
        stm_brake_pwm = 200
    else:
        s1 = None
        stm_brake_enable = 0
        stm_brake_pwm = 100

    t3 = f2.render('Stop', True, White, s1)
    t3Rect = t3.get_rect()
    t3Rect.center = (X // 10, 400)

def key_left(left):
    global t4, t4Rect
    global stm_steering_enable, stm_steering_pwm
    if left:
        l1 = Green
        stm_steering_enable = 1
        stm_steering_pwm = 0
    else:
        l1 = None
        stm_steering_enable = 0
        stm_steering_pwm = 100

    t4 = f2.render('Left', True, White, l1)
    t4Rect = t4.get_rect()
    t4Rect.center = (X // 10, 430)

def key_right(right):
    global t5, t5Rect
    global stm_steering_enable, stm_steering_pwm
    if right:
        r1 = Green
        stm_steering_enable = 1
        stm_steering_pwm = 200
    else:
        r1 = None
        stm_steering_enable = 0
        stm_steering_pwm = 100

    t5 = f2.render('Right', True, White, r1)
    t5Rect = t5.get_rect()
    t5Rect.center = (X // 10, 460)

def key_change_speed(step):
    global speed_index, speed, stm_accelerator_pwm
    new_index = max(0, min(len(speeds) - 1, speed_index + step))
    speed_index = new_index
    speed = speeds[speed_index]
    if current_direction == "forward":
        stm_accelerator_pwm = min(200, 100 + speed)
    elif current_direction == "backward":
        stm_accelerator_pwm = max(0, 100 - speed)
    #print(f"Speed: {speed}%")

def update_stm_servo_commands():
    """Populate all six STM32 servo command slots from the held keys."""
    global stm_servo_commands
    commands = [0, 0, 0, 0, 0, 0]

    # i/j/k/l control either the extinguisher or water/hose pair.
    # The selected pair is changed with the o key.
    if servo_set_control == 0:
        pan_index = 0       # Extinguisher pan
        tilt_index = 1      # Extinguisher tilt
    elif servo_set_control == 1:
        pan_index = 2       # Water/hose pan
        tilt_index = 3      # Water/hose tilt
    elif servo_set_control == 2:
        pan_index = 4       # Thermal camera
        tilt_index = 5      # Trigger

    if servo_set_control == 0:
        if pygame.K_j in held_servo_keys:
            commands[pan_index] = SERVO_LEFT
        elif pygame.K_l in held_servo_keys:
            commands[pan_index] = SERVO_RIGHT

        if pygame.K_i in held_servo_keys:
            commands[tilt_index] = SERVO_DOWN
        elif pygame.K_k in held_servo_keys:
            commands[tilt_index] = SERVO_UP
    elif servo_set_control == 1:
        if pygame.K_j in held_servo_keys:
            commands[pan_index] = SERVO_LEFT
        elif pygame.K_l in held_servo_keys:
            commands[pan_index] = SERVO_RIGHT

        if pygame.K_i in held_servo_keys:
            commands[tilt_index] = SERVO_UP
        elif pygame.K_k in held_servo_keys:
            commands[tilt_index] = SERVO_DOWN
    elif servo_set_control == 2:
        if pygame.K_i in held_servo_keys:
            commands[pan_index] = 106
        elif pygame.K_k in held_servo_keys:
            commands[pan_index] = 108

        if pygame.K_j in held_servo_keys:
            commands[tilt_index] = 105
        elif pygame.K_l in held_servo_keys:
            commands[tilt_index] = 107

    stm_servo_commands = commands

def toggle_servo_control():
    """Switch i/j/k/l between the water/hose and extinguisher servos."""
    global servo_set_control, servo_status_surface, servoRect
    servo_set_control = servo_set_control+1
    if servo_set_control > 2:
        servo_set_control = 0

    selected = SERVO_SET_NAMES[servo_set_control]
    servo_status_surface = f1.render(f"Servo set: {selected}", True, White)
    servoRect = servo_status_surface.get_rect()
    servoRect.center = (X - 150, Y - 20)
    #print(f"Servo control: {selected}")
    
def toggle_solenoid_control():
    global stm_solenoid_enable
    stm_solenoid_enable = not stm_solenoid_enable
    selected = "solenoid enabled" if stm_solenoid_enable else "solenoid disabled"
    #print(f"Solenoid enable: {selected}")

def main():
    global lidar_bus, last_stm_packet, held_servo_keys
    global thermal_status_surface, fire_status_surface
    fire_gpio_initialized = False
    try:
        fire_gpio_initialized = setup_fire_inputs()
        lidar_bus = SMBus(I2C_BUS)
        initial_distance_m = read_lidar_dist()
        if initial_distance_m is None:
            raise OSError(
                f"No valid LiDAR response at I2C address 0x{LIDAR_I2C_ADDRESS:02X}"
            )
        print(
            f"\nLiDAR connected over I2C bus {I2C_BUS} at "
            f"0x{LIDAR_I2C_ADDRESS:02X}; distance: {initial_distance_m:.2f} m"
        )
        print("\nCONTROLS:")
        print("w = forward")
        print("s = backward")
        print("a = left")
        print("d = right")
        print("space = hold brake")
        print("x = apply brake")
        print("j = pan left")
        print("l = pan right")
        print("i = tilt up")
        print("k = tilt down")
        print("o = toggle servo control")
        print("n = scan thermal camera")
        print("+ = speed up")
        print("- = slow down")

        while True:
            now = time.monotonic()
            for event in pygame.event.get():
                if event.type == pygame.QUIT:
                    raise SystemExit
                if event.type == pygame.WINDOWFOCUSLOST:
                    held_servo_keys.clear()
                    key_forward(False)
                    key_backward(False)
                    key_left(False)
                    key_right(False)
                if event.type == pygame.KEYDOWN:
                    if event.key in (pygame.K_i, pygame.K_j, pygame.K_k,
                                     pygame.K_l):
                        held_servo_keys.add(event.key)
                    if event.key == pygame.K_x:
                        key_stop(True)
                    if event.key == pygame.K_w or event.key == pygame.K_UP:
                        key_forward(True)
                    if event.key == pygame.K_s or event.key == pygame.K_DOWN:
                        key_backward(True)
                    if event.key == pygame.K_SPACE:
                        key_stop(True)
                    if event.key == pygame.K_a or event.key == pygame.K_LEFT:
                        key_left(True)
                    if event.key == pygame.K_d or event.key == pygame.K_RIGHT:
                        key_right(True)
                    if event.key == pygame.K_PLUS or event.key == pygame.K_KP_PLUS:
                        key_change_speed(1)
                    if event.key == pygame.K_MINUS or event.key == pygame.K_KP_MINUS:
                        key_change_speed(-1)
                    if event.key == pygame.K_o:
                        toggle_servo_control()
                    if event.key == pygame.K_m:
                        toggle_solenoid_control()
                    if event.key == pygame.K_n:
                        try:
                            x, y, max_temperature = capture_hottest_region()
                            thermal_status_surface = f1.render(
                                f"Hot: ({x:.3f}, {y:.3f})  Max: {max_temperature:.1f} C",
                                True,
                                White,
                            )
                        except Exception as exc:
                            print(f"TC001 capture error: {exc}")
                            thermal_status_surface = f1.render(
                                "TC001 capture error",
                                True,
                                Red,
                            )
                if event.type == pygame.KEYUP:
                    held_servo_keys.discard(event.key)
                    if event.key == pygame.K_w or event.key == pygame.K_UP:
                        key_forward(False)
                    if event.key == pygame.K_s or event.key == pygame.K_DOWN:
                        key_backward(False)
                    if event.key == pygame.K_SPACE:
                        key_stop(False)
                    if event.key == pygame.K_a or event.key == pygame.K_LEFT:
                        key_left(False)
                    if event.key == pygame.K_d or event.key == pygame.K_RIGHT:
                        key_right(False)
            update_stm_servo_commands()
            process_lidar()

            fire_bits, fire_class = read_fire_class()
            fire_status_surface = f1.render(
                f"Fire: {fire_class}" if fire_bits is None
                else f"Fire: {fire_class} ({fire_bits:03b})",
                True,
                Red if fire_bits is not None and fire_bits >= 0b011 else White,
            )
            fireRect = fire_status_surface.get_rect()
            fireRect.center = (X // 2, Y // 5)

            if now - last_stm_packet >= STM_PACKET_PERIOD_S:
                send_stm32_packet()
                last_stm_packet = now

            img_array = picam2.capture_array()
            img = pygame.surfarray.make_surface(np.flipud(np.rot90(img_array)))

            screen.blit(img, (0, 0))
            screen.blit(t1, t1Rect)
            screen.blit(t2, t2Rect)
            screen.blit(t3, t3Rect)
            screen.blit(t4, t4Rect)
            screen.blit(t5, t5Rect)
            screen.blit(t6, t6Rect)
            screen.blit(thermal_status_surface, tcRect)
            screen.blit(fire_status_surface, fireRect)
            screen.blit(servo_status_surface, servoRect)
            pygame.display.update()
    except (KeyboardInterrupt, SystemExit):
        pass
    finally:
        key_stop(True)
        send_stm32_packet()
        if stm32 is not None:
            stm32.close()
        if lidar_bus is not None:
            lidar_bus.close()
        if fire_gpio_initialized and GPIO is not None:
            GPIO.cleanup((FIRE_OUT1_PIN, FIRE_OUT2_PIN, FIRE_OUT3_PIN))
        try:
            key_forward(False)
            key_backward(False)
            key_left(False)
            key_right(False)
            picam2.stop()
            pygame.quit()
        except Exception as exc:
            print("Shutdown warning:", exc)

if __name__ == "__main__":
    main()
