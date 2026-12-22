module reduction;

import renderer.random.random;

public uint find_lowest_within_subgroup(float value)
{
    const float lowestValue = WaveActiveMin(value);
    const bool isBestCandidate = lowestValue == value;
    const uint4 bestCandidateBallot = WaveActiveBallot(isBestCandidate);
    return firstbitlow(bestCandidateBallot.x);
}

public uint find_lowest_within_subgroup_rand(float value, inout uint subgroupSeed)
{
    const float lowestValue = WaveActiveMin(value);
    const bool isBestCandidate = lowestValue == value;

    const uint4 bestCandidateBallot = WaveActiveBallot(isBestCandidate);
    const uint first = firstbitlow(bestCandidateBallot.x);
    const uint count = countbits(bestCandidateBallot.x);

    const uint choice = count > 0u ? (hash_pcg(subgroupSeed) % count) : 0u;
    uint index = first;
    const uint lane = WaveGetLaneIndex();

    for (uint relative = 0u; relative < choice; ++relative)
    {
        const uint4 maskedBallot = WaveActiveBallot(lane > index ? isBestCandidate : false);
        index = firstbitlow(maskedBallot.x);
    }

    return index;
}
