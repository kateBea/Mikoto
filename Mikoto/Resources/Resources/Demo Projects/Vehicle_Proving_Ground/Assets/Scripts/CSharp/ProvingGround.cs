using System;
using System.Globalization;
using Mikoto;

/// <summary>Rimac test-park controls, instruments, motor/tire layers and a mouse orbit camera.</summary>
// Test-park layout/handling inspiration: https://www.youtube.com/watch?v=QNQDtLFVQMY
public sealed class ProvingGround : EntityScript
{
    private const float KilometresPerHourPerMetrePerSecond = 3.6f;
    private const float DialMaximumSpeed = 360.0f;
    private const float MaximumSpeedKilometresPerHour = 300.0f;
    private const float SpeedLimiterFadeKilometresPerHour = 2.0f;
    private const float DialStartAngle = 135.0f;
    private const float DialSweep = 270.0f;
    private const float CameraYawSensitivity = 0.16f;
    private const float CameraPitchSensitivity = 0.12f;
    private const float MinimumCameraPitch = -80.0f;
    private const float MaximumCameraPitch = 80.0f;
    private const float DegreesToRadians = MathF.PI / 180.0f;

    private static readonly Vector3[] mSpawnPositions =
    [
        new(0.0f, 1.1f, -58.0f),
        new(-100.0f, 1.1f, -35.0f),
        new(75.0f, 1.1f, -30.0f),
        new(-48.0f, 1.1f, -110.0f),
        new(1050.0f, 1.1f, -300.0f),
        new(280.0f, 1.1f, 56.0f),
        new(-222.0f, 1.1f, -45.0f),
        new(219.0f, 1.1f, 340.0f),
        new(-231.0f, 1.1f, 330.0f)
    ];
    private static readonly string[] mZoneNames =
    ["CENTRAL STRUCTURES / RAISED DECKS", "SUSPENSION / SLALOM", "SMOOTH HILLS / WALL RAMPS", "VERTICAL LOOP / JUMPS", "HIGH-SPEED CIRCUIT", "SPIRAL CLIMB / SKY ROAD", "TUNNEL CHICANE", "PROGRESSIVE RHYTHM STRAIGHT", "LONG FLYOVER"];
    private static readonly float[] mSpawnHeadings = [0, 0, 0, 0, 0, 90, 0, 0, 0];
    private readonly bool[] mZoneKeysDown = new bool[mSpawnPositions.Length];

    private VehicleComponent mVehicle = null!;
    private TransformComponent mCar = null!;
    private TransformComponent mCamera = null!;
    private AudioSourceComponent mMotor = null!;
    private AudioSourceComponent mTires = null!;
    private CanvasElement mNeedle = null!;
    private CanvasElement mSpeed = null!;
    private CanvasElement mDirection = null!;
    private CanvasElement mTelemetry = null!;
    private CanvasElement mZone = null!;
    private CanvasElement mPower = null!;
    private CanvasElement mPowerLabel = null!;
    private CanvasElement mDistance = null!;
    private CanvasElement mDistanceLabel = null!;
    private CanvasElement mThrottleMeter = null!;
    private CanvasElement mBrakeMeter = null!;

    private int mCurrentZone;
    private float mYaw = 180.0f;
    private float mPitch = -6.0f;
    private float mSteering;
    private float mDisplaySpeed;
    private float mDisplayTime;
    private float mAudioTime;
    private float mTripMetres;
    private float mPeakSpeed;
    private float mMeasuredAcceleration;
    private float mPreviousForwardSpeed;
    private Vector2 mPreviousMouse;
    private bool mOrbiting;
    private bool mRightMouseWasDown;
    private bool mResetWasDown;

    public override void OnCreate()
    {
        mVehicle = Entity.GetComponent<VehicleComponent>();
        mCar = Entity.GetComponent<TransformComponent>();
        mCamera = Find("Driving Camera").GetComponent<TransformComponent>();
        mMotor = Find("Motor audio").GetComponent<AudioSourceComponent>();
        mTires = Find("Tire audio").GetComponent<AudioSourceComponent>();
        CanvasComponent canvas = Find("Driving HUD").GetComponent<CanvasComponent>();
        mNeedle = canvas.FindElement("Speedometer needle");
        mSpeed = canvas.FindElement("Speed readout");
        mDirection = canvas.FindElement("Direction readout");
        mTelemetry = canvas.FindElement("Telemetry");
        mZone = canvas.FindElement("Zone");
        mPower = canvas.FindElement("Drive power");
        mPowerLabel = canvas.FindElement("Drive power label");
        mDistance = canvas.FindElement("Camera distance");
        mDistanceLabel = canvas.FindElement("Camera distance label");
        mThrottleMeter = canvas.FindElement("Throttle meter");
        mBrakeMeter = canvas.FindElement("Brake meter");
        mNeedle.Rotation = DialStartAngle;
        mDisplayTime = 0.1f;
        mZone.Text = mZoneNames[0];
        UpdateCamera();
    }

    public override void OnUpdate(float timeStep)
    {
        float dt = MathF.Max(0.0f, timeStep);
        UpdateRespawn();
        Vector3 velocity = mVehicle.Velocity;
        float speedMetresPerSecond = MathF.Sqrt(velocity.X * velocity.X + velocity.Y * velocity.Y + velocity.Z * velocity.Z);
        float forwardSpeed = mVehicle.ForwardSpeed;
        float throttle = Axis(KeyCode.S, KeyCode.W);
        float brake = Input.IsKeyPressed(KeyCode.Space) || !Input.IsFocused ? 1.0f : 0.0f;
        float handBrake = Input.IsKeyPressed(KeyCode.LeftShift) || Input.IsKeyPressed(KeyCode.RightShift) ? 1.0f : 0.0f;

        // Jolt's sample brakes before reversing. This keeps S useful as a brake
        // while travelling forward rather than instantly applying reverse torque.
        // https://github.com/jrouwe/JoltPhysics/blob/master/Samples/Tests/Vehicle/VehicleConstraintTest.cpp
        if (throttle * forwardSpeed < -0.5f)
        {
            throttle = 0.0f;
            brake = 1.0f;
        }
        if (brake > 0.0f || handBrake > 0.0f)
        {
            throttle = 0.0f;
        }
        throttle *= 0.25f + 0.75f * mPower.Value;

        // A 300 km/h driving target, independent of the fixed 360 km/h dial.
        // Fade drive torque over the final 2 km/h rather than snapping velocity;
        // coasting, jumps and downhill motion remain physical. The scene's higher
        // engine torque supplies the headroom the old 700 Nm tune lacked.
        if (throttle * forwardSpeed > 0.0f)
        {
            float speedKilometresPerHour = MathF.Abs(forwardSpeed) * KilometresPerHourPerMetrePerSecond;
            throttle *= Math.Clamp((MaximumSpeedKilometresPerHour - speedKilometresPerHour) / SpeedLimiterFadeKilometresPerHour, 0.0f, 1.0f);
        }

        // The earlier limiter reduced lock even at parking speeds. Retain the
        // full 38-degree front-wheel lock up to 43 km/h, then taper gently for
        // faster driving; the response filter removes keyboard steps without
        // making a slalom input wait for the wheel to catch up.
        const float fullSteeringSpeed = 12.0f;
        const float highSpeedReduction = 0.025f;
        float steeringLimit = MathF.Max(0.45f, 1.0f / (1.0f + MathF.Max(0.0f, speedMetresPerSecond - fullSteeringSpeed) * highSpeedReduction));
        float desiredSteering = Axis(KeyCode.A, KeyCode.D) * steeringLimit;
        mSteering += (desiredSteering - mSteering) * (1.0f - MathF.Exp(-dt * 20.0f));
        mVehicle.SetInputs(throttle, mSteering, brake, handBrake);
        UpdateCamera();
        UpdateInstruments(dt, speedMetresPerSecond, forwardSpeed, throttle, MathF.Max(brake, handBrake));
        UpdateAudio(dt, velocity, speedMetresPerSecond, forwardSpeed, throttle, brake, handBrake);
    }

    private Entity Find(string name)
    {
        return Entity.Find(name) ?? throw new InvalidOperationException($"Missing proving-ground entity: {name}");
    }

    private void UpdateRespawn()
    {
        bool resetDown = Input.IsKeyPressed(KeyCode.R);
        bool reset = resetDown && !mResetWasDown;
        mResetWasDown = resetDown;
        for (int zone = 0; zone < mZoneKeysDown.Length; ++zone)
        {
            bool down = Input.IsKeyPressed((KeyCode)((int)KeyCode.D1 + zone));
            if (down && !mZoneKeysDown[zone])
            {
                mCurrentZone = zone;
                reset = true;
            }
            mZoneKeysDown[zone] = down;
        }
        // The ground has a finite 3.162 km extent; recover from falls outside it.
        if (mCar.Position.Y < -30.0f)
        {
            reset = true;
        }
        if (!reset)
        {
            return;
        }
        mVehicle.ResetPose(mSpawnPositions[mCurrentZone], new Vector3(0.0f, mSpawnHeadings[mCurrentZone], 0.0f));
        mSteering = 0.0f;
        mPreviousForwardSpeed = 0.0f;
        mMeasuredAcceleration = 0.0f;
        mYaw = 180.0f + mSpawnHeadings[mCurrentZone];
        mOrbiting = false;
        mZone.Text = mZoneNames[mCurrentZone];
        UpdateCamera();
    }

    private void UpdateCamera()
    {
        float distance = 4.0f + 12.0f * mDistance.Value;
        distance = Math.Clamp(distance * MathF.Exp(-Input.MouseScrollDelta.Y * 0.12f), 4.0f, 16.0f);
        mDistance.Value = (distance - 4.0f) / 12.0f;
        bool rightDown = Input.IsMouseButtonPressed(MouseButton.Right);
        if (!rightDown || !Input.IsFocused)
        {
            mOrbiting = false;
        }
        else if (!mRightMouseWasDown && Input.IsPointerOver)
        {
            mPreviousMouse = Input.MousePosition;
            mOrbiting = true;
        }
        else if (mOrbiting)
        {
            Vector2 mouse = Input.MousePosition;
            Vector2 delta = mouse - mPreviousMouse;
            mPreviousMouse = mouse;
            mYaw -= delta.X * CameraYawSensitivity;
            // Match AnimationPlayground.UpdateOrbit: mouse pitch crosses the
            // horizon, and collision limits how low the camera can physically go.
            // Keep the chosen view after release instead of snapping behind the car.
            mPitch = Math.Clamp(mPitch - delta.Y * CameraPitchSensitivity, MinimumCameraPitch, MaximumCameraPitch);
        }
        mRightMouseWasDown = rightDown;
        mYaw = MathF.IEEERemainder(mYaw, 360.0f);
        float yaw = mYaw * DegreesToRadians;
        float pitch = mPitch * DegreesToRadians;
        Vector3 offset = new(MathF.Sin(yaw) * MathF.Cos(pitch), -MathF.Sin(pitch), MathF.Cos(yaw) * MathF.Cos(pitch));
        Vector3 target = mCar.Position + new Vector3(0.0f, 0.25f, 0.0f);
        // Query static ramp/ground colliders so an orbit cannot continue behind
        // the obstacle it looks at. The camera has no physics body of its own.
        if (Entity.RaycastStatic(target, offset * distance, out Vector3 hit, out _))
        {
            Vector3 delta = hit - target;
            distance = MathF.Max(0.25f, MathF.Sqrt(delta.X * delta.X + delta.Y * delta.Y + delta.Z * delta.Z) - 0.2f);
        }
        mCamera.Position = target + offset * distance;
        mCamera.Rotation = new Vector3(mPitch, mYaw, 0.0f);
    }

    private void UpdateInstruments(float dt, float speed, float forwardSpeed, float throttle, float brake)
    {
        float kmh = speed * KilometresPerHourPerMetrePerSecond;
        mTripMetres += speed * dt;
        mPeakSpeed = MathF.Max(mPeakSpeed, kmh);
        // Smooth only the gauge needle, never physics speed. A fixed scale
        // keeps the dial's tick labels meaningful when drive power changes.
        mDisplaySpeed += (kmh - mDisplaySpeed) * (1.0f - MathF.Exp(-dt * 14.0f));
        mNeedle.Rotation = DialStartAngle + DialSweep * Math.Clamp(mDisplaySpeed / DialMaximumSpeed, 0.0f, 1.0f);
        mThrottleMeter.Value = MathF.Abs(throttle);
        mBrakeMeter.Value = brake;
        if (dt > 0.0001f)
        {
            mMeasuredAcceleration += ((forwardSpeed - mPreviousForwardSpeed) / dt - mMeasuredAcceleration) * (1.0f - MathF.Exp(-dt * 5.0f));
        }
        mPreviousForwardSpeed = forwardSpeed;
        mDisplayTime += dt;
        if (mDisplayTime < 0.1f)
        {
            return;
        }
        mDisplayTime = 0.0f;
        mSpeed.Text = kmh.ToString("000", CultureInfo.InvariantCulture);
        mDirection.Text = forwardSpeed < -0.5f ? "R" : forwardSpeed > 0.5f ? "D" : "N";
        mTelemetry.Text = FormattableString.Invariant($"TRIP {mTripMetres / 1000.0f:0.00} km   PEAK {mPeakSpeed:0} km/h   {mMeasuredAcceleration / 9.80665f:+0.00;-0.00;0.00} g");
        mPowerLabel.Text = FormattableString.Invariant($"DRIVE POWER  {25.0f + 75.0f * mPower.Value:0}%");
        mDistanceLabel.Text = FormattableString.Invariant($"CAMERA DISTANCE  {4.0f + 12.0f * mDistance.Value:0.0} m");
    }

    private void UpdateAudio(float dt, Vector3 velocity, float speed, float forwardSpeed, float throttle, float brake, float handBrake)
    {
        mAudioTime += dt;
        if (mAudioTime < 0.05f)
        {
            return;
        }
        mAudioTime = 0.0f;
        float planarSpeed = MathF.Sqrt(velocity.X * velocity.X + velocity.Z * velocity.Z);
        float lateralSpeed = MathF.Sqrt(MathF.Max(0.0f, planarSpeed * planarSpeed - forwardSpeed * forwardSpeed));
        // These are speed/load-driven sound-design layers, not a measured Nevera
        // motor model. Tire squeal uses lateral motion and braking as a proxy;
        // the current managed vehicle API does not expose per-wheel slip/contact.
        // Motor: https://opengameart.org/content/generator-loop (YCbCr, CC0).
        // Tires: https://opengameart.org/content/car-tire-squeal-skid-loop
        // (audible-edge/Tom Haigh, loop by qubodup, CC BY 3.0). See asset notices.
        float motorGain = (0.03f + MathF.Abs(throttle) * 0.18f + Math.Clamp(speed / 100.0f, 0.0f, 1.0f) * 0.08f);
        mMotor.SetPlayback(motorGain, 0.65f + Math.Clamp(speed / 75.0f, 0.0f, 1.0f) * 1.6f);
        float skid = Math.Clamp((lateralSpeed - 2.0f) * 0.08f + (brake * 0.12f + handBrake * 0.5f) * Math.Clamp(planarSpeed / 15.0f, 0.0f, 1.0f), 0.0f, 0.6f);
        mTires.SetPlayback(skid, 0.95f + Math.Clamp(planarSpeed / 90.0f, 0.0f, 1.0f) * 0.2f);
    }

    public override void OnDestroy()
    {
        if (mVehicle != null)
        {
            mVehicle.SetInputs(0.0f, 0.0f, 0.0f);
        }
        if (mMotor != null)
        {
            mMotor.SetPlayback(0.0f, 1.0f, false);
        }
        if (mTires != null)
        {
            mTires.SetPlayback(0.0f, 1.0f, false);
        }
    }

    private static float Axis(KeyCode negative, KeyCode positive)
    {
        return (Input.IsKeyPressed(positive) ? 1.0f : 0.0f) - (Input.IsKeyPressed(negative) ? 1.0f : 0.0f);
    }
}
