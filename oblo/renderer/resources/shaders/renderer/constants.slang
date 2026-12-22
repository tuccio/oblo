module constants;

public static const float FLOAT_PI = 3.1415926535897931f;
public static const float FLOAT_INV_PI = 0.31830988618379069f;

public float float_positive_infinity()
{
    return asfloat(0x7F800000u);
}

public float float_negative_infinity()
{
    return asfloat(0xFF800000u);
}
