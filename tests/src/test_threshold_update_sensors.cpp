#include "dbus_environment.hpp"
#include "discrete_threshold.hpp"
#include "helpers.hpp"
#include "mocks/clock_mock.hpp"
#include "mocks/sensor_mock.hpp"
#include "mocks/trigger_action_mock.hpp"
#include "numeric_threshold.hpp"
#include "on_change_threshold.hpp"
#include "utils/conv_container.hpp"

#include <gmock/gmock.h>

using namespace testing;
using namespace std::chrono_literals;

namespace
{

template <class Threshold>
class UpdateSensorsFixtureBase : public Test
{
  public:
    std::vector<std::shared_ptr<SensorMock>> sensorMocks = {
        std::make_shared<NiceMock<SensorMock>>(),
        std::make_shared<NiceMock<SensorMock>>()};
    std::shared_ptr<SensorMock> extraSensor =
        std::make_shared<NiceMock<SensorMock>>();
    std::unique_ptr<TriggerActionMock> actionMockPtr =
        std::make_unique<NiceMock<TriggerActionMock>>();
    TriggerActionMock& actionMock = *actionMockPtr;
    std::string triggerId = "MyTrigger";
    std::shared_ptr<Threshold> sut;

    void SetUp() override
    {
        ON_CALL(*sensorMocks[0], getName()).WillByDefault(Return("Sensor1"));
        ON_CALL(*sensorMocks[1], getName()).WillByDefault(Return("Sensor2"));
        ON_CALL(*extraSensor, getName()).WillByDefault(Return("Sensor3"));
    }

    std::vector<std::unique_ptr<interfaces::TriggerAction>> makeActions()
    {
        std::vector<std::unique_ptr<interfaces::TriggerAction>> actions;
        actions.push_back(std::move(actionMockPtr));
        return actions;
    }

    Sensors allSensors() const
    {
        return utils::convContainer<std::shared_ptr<interfaces::Sensor>>(
            sensorMocks);
    }

    Sensors replacedSensors() const
    {
        std::vector<std::shared_ptr<SensorMock>> list = {sensorMocks[1],
                                                         extraSensor};
        return utils::convContainer<std::shared_ptr<interfaces::Sensor>>(list);
    }

    void expectReplacementWhenInitialized()
    {
        sut->initialize();

        EXPECT_CALL(*extraSensor, registerForUpdates(_));
        EXPECT_CALL(*sensorMocks[0], unregisterFromUpdates(_));
        EXPECT_CALL(*sensorMocks[1], registerForUpdates(_)).Times(0);
        EXPECT_CALL(*sensorMocks[1], unregisterFromUpdates(_)).Times(0);

        sut->updateSensors(replacedSensors());
    }

    void expectNoRegistrationWhenNotInitialized()
    {
        EXPECT_CALL(*extraSensor, registerForUpdates(_)).Times(0);
        EXPECT_CALL(*sensorMocks[0], unregisterFromUpdates(_)).Times(0);

        sut->updateSensors(replacedSensors());
    }
};

class TestNumericUpdateSensors :
    public UpdateSensorsFixtureBase<NumericThreshold>
{
  public:
    void SetUp() override
    {
        UpdateSensorsFixtureBase::SetUp();
        sut = std::make_shared<NumericThreshold>(
            DbusEnvironment::getIoc(), triggerId, allSensors(), makeActions(),
            0ms, numeric::Direction::increasing, 90.0,
            numeric::Type::upperCritical,
            std::make_unique<NiceMock<ClockMock>>());
    }
};

class TestDiscreteUpdateSensors :
    public UpdateSensorsFixtureBase<DiscreteThreshold>
{
  public:
    void SetUp() override
    {
        UpdateSensorsFixtureBase::SetUp();
        sut = std::make_shared<DiscreteThreshold>(
            DbusEnvironment::getIoc(), triggerId, allSensors(), makeActions(),
            0ms, "90.0", "threshold", discrete::Severity::critical,
            std::make_unique<NiceMock<ClockMock>>());
    }
};

class TestOnChangeUpdateSensors :
    public UpdateSensorsFixtureBase<OnChangeThreshold>
{
  public:
    void SetUp() override
    {
        UpdateSensorsFixtureBase::SetUp();
        sut = std::make_shared<OnChangeThreshold>(
            triggerId, allSensors(), makeActions(),
            std::make_unique<NiceMock<ClockMock>>());
    }
};

} // namespace

TEST_F(TestNumericUpdateSensors,
       registersNewAndUnregistersRemovedWhenInitialized)
{
    expectReplacementWhenInitialized();
}

TEST_F(TestNumericUpdateSensors, doesNotTouchSensorsWhenNotInitialized)
{
    expectNoRegistrationWhenNotInitialized();
}

TEST_F(TestNumericUpdateSensors, newSensorIsUsableAfterUpdate)
{
    sut->updateSensors(replacedSensors());

    EXPECT_CALL(actionMock, commit(_, _, "Sensor3", _, _)).Times(0);
    sut->sensorUpdated(*extraSensor, 0ms, 10.0);
}

TEST_F(TestDiscreteUpdateSensors,
       registersNewAndUnregistersRemovedWhenInitialized)
{
    expectReplacementWhenInitialized();
}

TEST_F(TestDiscreteUpdateSensors, doesNotTouchSensorsWhenNotInitialized)
{
    expectNoRegistrationWhenNotInitialized();
}

TEST_F(TestOnChangeUpdateSensors,
       registersNewAndUnregistersRemovedWhenInitialized)
{
    expectReplacementWhenInitialized();
}

TEST_F(TestOnChangeUpdateSensors, doesNotTouchSensorsWhenNotInitialized)
{
    expectNoRegistrationWhenNotInitialized();
}

TEST_F(TestOnChangeUpdateSensors, replacedSensorsStillCommitOnChange)
{
    sut->updateSensors(replacedSensors());

    EXPECT_CALL(actionMock, commit("MyTrigger", Eq(std::nullopt), "Sensor3", _,
                                   TriggerValue(42.0)));

    sut->sensorUpdated(*extraSensor, 0ms, 1.0);
    sut->sensorUpdated(*extraSensor, 1ms, 42.0);
}
