/**
 * @file DFOModule_test.cxx Test application that tests and demonstrates
 * the functionality of the DFOModule class.
 *
 * This is part of the DUNE DAQ Application Framework, copyright 2020.
 * Licensing/copyright details are in the COPYING file that you should have
 * received with this code.
 */

#include "DFOModule.hpp"

#include "dfmessages/DataflowStatus.hpp"
#include "dfmessages/DataflowStatusRequest.hpp"
#include "dfmessages/TriggerInhibit.hpp"
#include "dfmodules/CommonIssues.hpp"
#include "dfmodules/opmon/DFOModule.pb.h"
#include "iomanager/IOManager.hpp"
#include "iomanager/Sender.hpp"
#include "opmonlib/TestOpMonManager.hpp"

#define BOOST_TEST_MODULE DFOModule_test // NOLINT

#include "boost/test/unit_test.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace dunedaq::dfmodules;

namespace dunedaq {

struct EnvFixture
{
  EnvFixture() { setenv("DUNEDAQ_PARTITION", "partition_name", 0); }
};
BOOST_TEST_GLOBAL_FIXTURE(EnvFixture);

std::unordered_map<dfmessages::trigger_number_t, dfmessages::DataflowStatusRequest> received_status_requests;
std::unordered_map<dfmessages::trigger_number_t, dfmessages::DataflowStatusRequest> received_status_requests_1;

void
send_status(dfmessages::DataflowStatus status)
{
  auto iom = iomanager::IOManager::get();
  TLOG() << "Sending DataflowStatus with trigger number " << status.trigger_id.trigger_number << " connection "
         << status.decision_destination << " to DFO";
  iom->get_sender<dfmessages::DataflowStatus>("df_status")->send(std::move(status), iomanager::Sender::s_block);
}

struct CfgFixture
{
  CfgFixture()
  {
    std::string oksConfig = "oksconflibs:test/config/datafloworchestrator_test.data.xml";
    std::string appName = "TestApp";
    std::string sessionName = "partition_name";
    cfgMgr = std::make_shared<dunedaq::appfwk::ConfigurationManager>(oksConfig, appName, sessionName);
    get_iomanager()->configure(sessionName, cfgMgr->get_queues(), cfgMgr->get_networkconnections(), nullptr, opmgr);

    status_0.decision_destination = "trigdec_df0";
    status_0.request_destination = "df_status_request_df0";
    status_0.trigger_id.trigger_number = 0;
    status_0.trigger_id.run_number = 1;
    status_0.trigger_type_mask = 0xFFFFFFFF;
    status_0.is_busy = false;
    status_0.busy_threshold = 1;
    status_0.free_threshold = 0;

    status_1 = status_0;
    status_1.decision_destination = "trigdec_df1";
    status_1.request_destination = "df_status_request_df1";
  }
  ~CfgFixture() { get_iomanager()->reset(); }

  auto get_dfo_info()
  {

    opmgr.collect();
    auto opmon_facility = opmgr.get_backend_facility();
    auto list = opmon_facility->get_entries(std::regex(".*DFOInfo"));
    BOOST_REQUIRE_EQUAL(list.size(), 1);
    const auto& entry = list.front();
    return opmonlib::from_entry<dfmodules::opmon::DFOInfo>(entry);
  }

  void recv_status_request(const dfmessages::DataflowStatusRequest& request)
  {
    TLOG() << "Received DataflowStatusRequest with trigger number " << request.trigger_id.trigger_number << " from DFO";
    received_status_requests[request.trigger_id.trigger_number] = request;

    if (auto_respond_to_status_requests_0 && request.reply_destination == "df_status") {
      std::lock_guard<std::mutex> lock(status_mutex);
      auto reply = status_0;
      reply.trigger_id = request.trigger_id;
      send_status(reply);
    }
  }

  void recv_status_request_1(const dfmessages::DataflowStatusRequest& request)
  {
    TLOG() << "Received DataflowStatusRequest with trigger number " << request.trigger_id.trigger_number
           << " from DFO on connection 1";
    received_status_requests_1[request.trigger_id.trigger_number] = request;

    if (auto_respond_to_status_requests_1 && request.reply_destination == "df_status") {
      std::lock_guard<std::mutex> lock(status_mutex);
      auto reply = status_1;
      reply.trigger_id = request.trigger_id;
      send_status(reply);
    }
  }

  dunedaq::opmonlib::TestOpMonManager opmgr;
  std::shared_ptr<dunedaq::appfwk::ConfigurationManager> cfgMgr;

  // For auto-responding to StatusRequests
  std::atomic<bool> auto_respond_to_status_requests_0 = false;
  std::atomic<bool> auto_respond_to_status_requests_1 = false;
  std::mutex status_mutex;
  dfmessages::DataflowStatus status_0;
  dfmessages::DataflowStatus status_1;
};

std::vector<dfmessages::TriggerDecision> received_decisions;
void
recv_trigdec(const dfmessages::TriggerDecision& decision)
{
  TLOG() << "Received TriggerDecision with trigger number " << decision.trigger_number << " from DFO";
  received_decisions.push_back(decision);
}

std::vector<dfmessages::TriggerDecision> received_decisions_1;
void
recv_trigdec_df1(const dfmessages::TriggerDecision& decision)
{
  TLOG() << "Received TriggerDecision with trigger number " << decision.trigger_number << " from DFO on connection 1";
  received_decisions_1.push_back(decision);
}

void
send_trigdec(dfmessages::trigger_number_t trigger_number,
             bool different_run = false,
             uint64_t trigger_type = 1) // NOLINT(build/unsigned)
{
  dunedaq::dfmessages::TriggerDecision td;
  td.trigger_number = trigger_number;
  td.run_number = different_run ? 2 : 1;
  td.trigger_timestamp = 1;
  td.trigger_type = trigger_type;
  td.readout_type = dunedaq::dfmessages::ReadoutType::kLocalized;
  auto iom = iomanager::IOManager::get();
  TLOG() << "Sending TriggerDecision with trigger number " << trigger_number << " to DFO";
  iom->get_sender<dfmessages::TriggerDecision>("trigdec")->send(std::move(td), iomanager::Sender::s_block);
}

std::atomic<bool> busy_signal_recvd = false;
void
recv_triginh(const dfmessages::TriggerInhibit& inhibit)
{
  TLOG() << "Received TriggerInhibit with busy=" << std::boolalpha << inhibit.busy << " from DFO";
  busy_signal_recvd = inhibit.busy;
}

BOOST_FIXTURE_TEST_SUITE(DFOModule_test, CfgFixture)

BOOST_AUTO_TEST_CASE(CopyAndMoveSemantics)
{
  BOOST_REQUIRE(!std::is_copy_constructible_v<DFOModule>);
  BOOST_REQUIRE(!std::is_copy_assignable_v<DFOModule>);
  BOOST_REQUIRE(!std::is_move_constructible_v<DFOModule>);
  BOOST_REQUIRE(!std::is_move_assignable_v<DFOModule>);
}

BOOST_AUTO_TEST_CASE(Constructor)
{
  auto dfo = appfwk::make_module("DFOModule", "test");
}

BOOST_AUTO_TEST_CASE(Init)
{
  auto dfo = appfwk::make_module("DFOModule", "test");
  dfo->init(cfgMgr);
}

BOOST_AUTO_TEST_CASE(Commands)
{
  auto dfo = appfwk::make_module("DFOModule", "test");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  // start sends a TriggerInhibit
  auto iom = iomanager::IOManager::get();
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);

  dfo->execute_command("conf", null_data);
  dfo->execute_command("start", start_data);
  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  auto metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);
  BOOST_REQUIRE_EQUAL(metric.forwarding_decision(), 0);
  BOOST_REQUIRE_EQUAL(metric.waiting_for_decision(), 0);
  BOOST_REQUIRE_EQUAL(metric.deciding_destination(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 0);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);
}

BOOST_AUTO_TEST_CASE(DataFlow)
{
  auto dfo = appfwk::make_module("DFOModule", "test");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);

  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback(recv_trigdec);
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([this](const auto& request) { recv_status_request(request); });

  send_trigdec(1, true);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // Note: Counters are reset by calling get_dfo_info!
  auto metric = get_dfo_info();

  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 0);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 0);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  send_trigdec(1);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  BOOST_REQUIRE_EQUAL(busy_signal_recvd.load(), true);

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 1);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 0);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  BOOST_REQUIRE_EQUAL(busy_signal_recvd.load(), true);

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 1);
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 0);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  BOOST_REQUIRE_EQUAL(received_status_requests.size(), 1);
  BOOST_REQUIRE(received_status_requests.find(1) != received_status_requests.end());
  BOOST_REQUIRE_EQUAL(received_status_requests[1].reply_destination, "df_status");

  status_0.trigger_id.trigger_number = 1;
  send_status(status_0);
  BOOST_REQUIRE_EQUAL(busy_signal_recvd.load(), true);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  BOOST_REQUIRE_EQUAL(busy_signal_recvd.load(), false);

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 1);
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 1);
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 0);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 1);

  BOOST_REQUIRE_EQUAL(received_decisions.size(), 1);
  BOOST_REQUIRE_EQUAL(received_decisions[0].trigger_number, 1);
  status_0.trigger_id.trigger_number = 0;
  status_0.triggers_building.insert({ 1, 1 });
  status_0.is_busy = true;
  received_decisions.clear();

  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  BOOST_REQUIRE_EQUAL(busy_signal_recvd.load(), true);

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 1);
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 0);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 1);

  status_0.triggers_building.clear();
  status_0.recently_completed_triggers.insert({ { 1, 1 }, 0 });
  status_0.is_busy = false;
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  BOOST_REQUIRE_EQUAL(busy_signal_recvd.load(), false);

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 1);
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 1);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  auto start_time = std::chrono::steady_clock::now();
  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);
  BOOST_REQUIRE(std::chrono::steady_clock::now() - start_time < std::chrono::milliseconds(200));

  dec_recv->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
}

BOOST_AUTO_TEST_CASE(DelayedStatusResponse)
{
  TLOG() << "Test case DelayedStatusResponse BEGIN";
  auto dfo = appfwk::make_module("DFOModule", "test");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);

  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  received_decisions.clear();
  received_status_requests.clear();
  busy_signal_recvd.store(false);

  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback(recv_trigdec);
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([this](const auto& request) { recv_status_request(request); });

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  auto metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 0);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);

  // Send trigger decision
  send_trigdec(10);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  BOOST_REQUIRE_EQUAL(busy_signal_recvd.load(), true);

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 1);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);

  // Send initial heartbeat status
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 1);

  BOOST_REQUIRE_EQUAL(received_status_requests.size(), 1);
  BOOST_REQUIRE(received_status_requests.find(10) != received_status_requests.end());

  // Simulate delayed response by NOT sending status for trigger 10 immediately
  // Wait to ensure timeout period could expire
  std::this_thread::sleep_for(std::chrono::milliseconds(300));

  // The decision should still be pending (not sent yet)
  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  // Now send the delayed status response for trigger 10
  status_0.trigger_id.trigger_number = 10;
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  // Now the decision should be dispatched
  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.statuses_received(), 1);
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 1);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 1);

  BOOST_REQUIRE_EQUAL(received_decisions.size(), 1);
  BOOST_REQUIRE_EQUAL(received_decisions[0].trigger_number, 10);

  // Complete the trigger
  status_0.trigger_id.trigger_number = 0;
  status_0.triggers_building.insert({ 1, 10 });
  status_0.is_busy = true;
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  status_0.triggers_building.clear();
  status_0.recently_completed_triggers.insert({ { 1, 10 }, 0 });
  status_0.is_busy = false;
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 1);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  dec_recv->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
  TLOG() << "Test case DelayedStatusResponse END";
}

BOOST_AUTO_TEST_CASE(LateDecisionAfterCompletion)
{
  // A TriggerDecision arriving after the DF app reported its trigger completed must not be dispatched again
  TLOG() << "Test case LateDecisionAfterCompletion BEGIN";
  auto dfo = appfwk::make_module("DFOModule", "test");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);

  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  received_decisions.clear();
  received_status_requests.clear();
  busy_signal_recvd.store(false);

  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback(recv_trigdec);
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([this](const auto& request) { recv_status_request(request); });

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  auto& status = status_0;
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  send_trigdec(7);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  status.trigger_id.trigger_number = 7;
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  BOOST_REQUIRE_EQUAL(received_decisions.size(), 1);

  status.trigger_id.trigger_number = 0;
  status.recently_completed_triggers.insert({ { 1, 7 }, 0 });
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // Note: Counters are reset by calling get_dfo_info!
  auto metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 1);
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 1);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  // The TriggerDecision for trigger 7 arrives again, as at a DFO that fell behind; the status keeps
  // listing 7 as recently completed
  received_decisions.clear();
  received_status_requests.clear();
  send_trigdec(7);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  status.trigger_id.trigger_number = 7;
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  // Dropped at once: no new status requests, no dispatch
  metric = get_dfo_info();
  BOOST_CHECK_EQUAL(received_status_requests.count(7), 0);
  BOOST_CHECK_EQUAL(metric.decisions_sent(), 0);
  BOOST_CHECK_EQUAL(received_decisions.size(), 0);
  BOOST_CHECK_EQUAL(metric.pending_trigger_decisions(), 0);

  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  dec_recv->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
  TLOG() << "Test case LateDecisionAfterCompletion END";
}

BOOST_AUTO_TEST_CASE(CompletionDuringAssignment)
{
  // A trigger completed (through another DFO) while this DFO waits for a slot must be given up, not retried
  TLOG() << "Test case CompletionDuringAssignment BEGIN";
  auto dfo = appfwk::make_module("DFOModule", "test");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);

  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  received_decisions.clear();
  received_status_requests.clear();
  busy_signal_recvd.store(false);

  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback(recv_trigdec);
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([this](const auto& request) { recv_status_request(request); });

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  auto& status = status_0;
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // The DFO asks for a slot for trigger 7; the DF app answers that 7 is already completed, first in a
  // heartbeat and then in every reply
  send_trigdec(7);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  BOOST_CHECK_EQUAL(received_status_requests.count(7), 1);
  status.recently_completed_triggers.insert({ { 1, 7 }, 0 });
  send_status(status);
  status.trigger_id.trigger_number = 7;
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));

  // Note: Counters are reset by calling get_dfo_info!
  auto metric = get_dfo_info();
  BOOST_CHECK_EQUAL(metric.decisions_sent(), 0);
  BOOST_CHECK_EQUAL(received_decisions.size(), 0);
  BOOST_CHECK_EQUAL(metric.pending_trigger_decisions(), 0);

  // The DFO is free again: the next trigger is assigned
  send_trigdec(8);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  status.trigger_id.trigger_number = 8;
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  // Checks, not requirements: the DFO must be drained even if it is still retrying trigger 7
  BOOST_CHECK_EQUAL(received_decisions.size(), 1);
  if (!received_decisions.empty()) {
    BOOST_CHECK_EQUAL(received_decisions[0].trigger_number, 8);
  }

  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  dec_recv->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
  TLOG() << "Test case CompletionDuringAssignment END";
}

BOOST_AUTO_TEST_CASE(CompletionReportedByAnotherDFApp)
{
  // A trigger that one DF app reports completed must not be sent to another DF app that still offers a slot
  TLOG() << "Test case CompletionReportedByAnotherDFApp BEGIN";
  auto dfo = appfwk::make_module("DFOModule", "test_realloc");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);

  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  received_decisions.clear();
  received_decisions_1.clear();
  received_status_requests.clear();
  received_status_requests_1.clear();
  busy_signal_recvd.store(false);

  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback(recv_trigdec);
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([this](const auto& request) { recv_status_request(request); });
  auto dec_recv_1 = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df1");
  dec_recv_1->add_callback(recv_trigdec_df1);
  auto req_recv_1 = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df1");
  req_recv_1->add_callback([this](const auto& request) { recv_status_request_1(request); });

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  auto& status = status_0;
  send_status(status);

  // A second DF app, which nothing is ever sent to in this test
  send_status(status_1);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // The other DF app reports trigger 7 completed, then the first one offers a slot for it
  send_trigdec(7);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  BOOST_CHECK_EQUAL(received_status_requests.count(7), 1);
  status_1.recently_completed_triggers.insert({ { 1, 7 }, 0 });
  send_status(status_1);
  status.trigger_id.trigger_number = 7;
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));

  // Note: Counters are reset by calling get_dfo_info!
  auto metric = get_dfo_info();
  BOOST_CHECK_EQUAL(metric.decisions_sent(), 0);
  BOOST_CHECK_EQUAL(received_decisions.size(), 0);
  BOOST_CHECK_EQUAL(received_decisions_1.size(), 0);
  BOOST_CHECK_EQUAL(metric.pending_trigger_decisions(), 0);

  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  dec_recv->remove_callback();
  dec_recv_1->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
  req_recv_1->remove_callback();
  TLOG() << "Test case CompletionReportedByAnotherDFApp END";
}

BOOST_AUTO_TEST_CASE(BuildingReportedDuringAssignment)
{
  // A trigger that a DF app reports as building goes to that DF app, without a slot being chosen for it
  TLOG() << "Test case BuildingReportedDuringAssignment BEGIN";
  auto dfo = appfwk::make_module("DFOModule", "test");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);

  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  received_decisions.clear();
  received_status_requests.clear();
  busy_signal_recvd.store(false);

  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback(recv_trigdec);
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([this](const auto& request) { recv_status_request(request); });

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  auto& status = status_0;
  status.busy_threshold = 2;
  status.free_threshold = 1;
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // The DF app never replies to the request for trigger 7, so no slot can be chosen from replies
  send_trigdec(7);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  BOOST_CHECK_EQUAL(received_status_requests.count(7), 1);
  status.triggers_building.insert({ 1, 7 });
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));

  // Note: Counters are reset by calling get_dfo_info!
  auto metric = get_dfo_info();
  BOOST_CHECK_EQUAL(metric.decisions_sent(), 1);
  BOOST_CHECK_EQUAL(received_decisions.size(), 1);
  if (!received_decisions.empty()) {
    BOOST_CHECK_EQUAL(received_decisions[0].trigger_number, 7);
  }
  BOOST_CHECK_EQUAL(metric.pending_trigger_decisions(), 1);

  status.triggers_building.clear();
  status.recently_completed_triggers.insert({ { 1, 7 }, 0 });
  send_status(status);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  dec_recv->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
  TLOG() << "Test case BuildingReportedDuringAssignment END";
}

BOOST_AUTO_TEST_CASE(UnresponsiveDFAppRecovery)
{
  TLOG() << "Test case UnresponsiveDFAppRecovery BEGIN";
  auto dfo = appfwk::make_module("DFOModule", "test");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);

  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  received_decisions.clear();
  received_status_requests.clear();
  busy_signal_recvd.store(false);

  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback(recv_trigdec);
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([this](const auto& request) { recv_status_request(request); });

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  // Send initial heartbeat status from the DF app
  status_0.busy_threshold = 2;

  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // Send first trigger decision - should be assigned to trigdec_df0
  send_trigdec(30);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  auto metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 1);

  // Respond with status for trigger 30
  status_0.trigger_id.trigger_number = 30;
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  BOOST_REQUIRE(received_decisions.size() >= 1);
  BOOST_REQUIRE_EQUAL(received_decisions.back().trigger_number, 30);

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 1);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 1);

  // Mark trigger 30 as building
  status_0.trigger_id.trigger_number = 0;
  status_0.triggers_building.insert({ 1, 30 });
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // Now simulate the DF app becoming unresponsive by:
  // 1. Waiting for the heartbeat timeout (5 seconds as per ReceivedDataflowStatus default)
  // 2. NOT sending any more status messages
  TLOG() << "Waiting for DF app to become stale (5+ seconds)...";
  std::this_thread::sleep_for(std::chrono::milliseconds(5500));

  // At this point, the DF app status should be marked as stale (status_updated = false)
  // Send a second trigger decision - it should not be assigned to trigdec_df0 because it's stale
  send_trigdec(31);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 1);

  // The DFO should not request status, since the DF app is unresponsive
  BOOST_REQUIRE(received_status_requests.find(31) == received_status_requests.end());

  // Wait for request timeout - decision should not be dispatched
  std::this_thread::sleep_for(std::chrono::milliseconds(300));

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 0); // No decision sent because no DF app available

  // The DFO should now be in a busy state because no DF apps are responsive
  BOOST_REQUIRE_EQUAL(busy_signal_recvd.load(), true);

  // Now simulate recovery: the DF app becomes responsive again with fresh heartbeat
  status_0.trigger_id.trigger_number = 0;
  status_0.triggers_building.clear();           // Clear the stale state
  status_0.triggers_building.insert({ 1, 30 }); // Still building trigger 30
  status_0.is_busy = false;
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // The DF app should now be marked as available again (status_updated = true)
  // The pending trigger decision 31 should now be assignable
  BOOST_REQUIRE(received_status_requests.find(31) != received_status_requests.end());

  // Respond to status request for trigger 31
  status_0.trigger_id.trigger_number = 31;
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  // Now trigger 31 should be dispatched
  BOOST_REQUIRE(received_decisions.size() >= 2);
  bool found_31 = false;
  for (const auto& dec : received_decisions) {
    if (dec.trigger_number == 31) {
      found_31 = true;
      break;
    }
  }
  BOOST_REQUIRE(found_31);

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 1);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 2);

  // Complete both triggers
  status_0.trigger_id.trigger_number = 0;
  status_0.triggers_building.insert({ 1, 31 });
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  status_0.triggers_building.clear();
  status_0.recently_completed_triggers.insert({ { 1, 30 }, 0 });
  status_0.recently_completed_triggers.insert({ { 1, 31 }, 0 });
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 2);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  dec_recv->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
  TLOG() << "Test case UnresponsiveDFAppRecovery END";
}

BOOST_AUTO_TEST_CASE(Reallocate_Building)
{
  TLOG() << "Test case Reallocate_Building BEGIN";
  auto dfo = appfwk::make_module("DFOModule", "test_realloc");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);

  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  received_decisions.clear();
  received_status_requests.clear();
  received_decisions_1.clear();
  received_status_requests_1.clear();
  busy_signal_recvd.store(false);

  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback(recv_trigdec);
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([this](const auto& request) { recv_status_request(request); });
  auto dec_recv_1 = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df1");
  dec_recv_1->add_callback(recv_trigdec_df1);
  auto req_recv_1 = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df1");
  req_recv_1->add_callback([this](const auto& request) { recv_status_request_1(request); });
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  // Send initial heartbeat status from the DF app
  status_0.busy_threshold = 2;
  status_1.busy_threshold = 2;

  std::atomic<bool> send_status_0 = true;
  std::atomic<bool> send_status_1 = true;
  std::jthread heartbeat_thread([&](std::stop_token stoken) {
    while (!stoken.stop_requested()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      std::lock_guard<std::mutex> lock(status_mutex);
      if (send_status_0) {
        send_status(status_0);
      }
      if (send_status_1) {
        send_status(status_1);
      }
    }
  });

  // Turn on auto-replies
  auto_respond_to_status_requests_0 = true;
  auto_respond_to_status_requests_1 = true;

  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // Send first trigger decision - should be assigned to trigdec_df0
  send_trigdec(30);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  auto metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_received(), 1);

  // Wait for response with status for trigger 30
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  BOOST_REQUIRE_EQUAL(received_decisions.size(), 1);
  BOOST_REQUIRE_EQUAL(received_decisions.back().trigger_number, 30);
  BOOST_REQUIRE_EQUAL(received_decisions_1.size(), 0);

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_sent(), 1);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 1);

  // Mark trigger 30 as building
  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_0.trigger_id.trigger_number = 0;
    status_0.triggers_building.insert({ 1, 30 });
    send_status(status_0);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // Now simulate the DF app becoming unresponsive by:
  // 1. Waiting for the heartbeat timeout (5 seconds as per ReceivedDataflowStatus default)
  // 2. NOT sending any more status messages
  TLOG() << "Waiting for DF app to become stale (5+ seconds)...";
  send_status_0 = false;
  auto_respond_to_status_requests_0 = false;
  std::this_thread::sleep_for(std::chrono::milliseconds(5500));
  TLOG() << "trigdec_df0 should now be stale, and send trigger 30 to trigdec_df1";

  // At this point, the DF app status should be marked as stale (status_updated = false)
  // Since trigger 30 is building and reallocation is on, trigdec_df1 should receive trigger 30
  BOOST_REQUIRE_GE(received_decisions_1.size(), 1);
  BOOST_REQUIRE_EQUAL(received_decisions_1.back().trigger_number, 30);

  // Complete the reallocated trigger
  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_1.trigger_id.trigger_number = 0;
    status_1.triggers_building.insert({ 1, 30 });
    send_status(status_1);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_1.triggers_building.clear();
    status_1.recently_completed_triggers.insert({ { 1, 30 }, 0 });
    send_status(status_1);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  metric = get_dfo_info();
  BOOST_REQUIRE_EQUAL(metric.decisions_completed(), 1);
  BOOST_REQUIRE_EQUAL(metric.pending_trigger_decisions(), 0);

  heartbeat_thread.request_stop();
  heartbeat_thread.join();
  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  dec_recv->remove_callback();
  dec_recv_1->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
  req_recv_1->remove_callback();
  TLOG() << "Test case Reallocate_Building END";
}

struct TestReceipts
{
  void decision(size_t app, const dfmessages::TriggerDecision& decision)
  {
    std::lock_guard<std::mutex> lock(mutex);
    decisions.at(app).push_back(decision);
    changed.notify_all();
  }

  void request(size_t app, const dfmessages::DataflowStatusRequest& request, CfgFixture& fixture)
  {
    {
      std::lock_guard<std::mutex> lock(mutex);
      requests.at(app).insert(request.trigger_id.trigger_number);
      changed.notify_all();
    }
    const auto& enabled =
      app == 0 ? fixture.auto_respond_to_status_requests_0 : fixture.auto_respond_to_status_requests_1;
    if (enabled && request.reply_destination == "df_status") {
      std::lock_guard<std::mutex> lock(fixture.status_mutex);
      auto reply = app == 0 ? fixture.status_0 : fixture.status_1;
      reply.trigger_id = request.trigger_id;
      reply.iteration_number = request.iteration_number;
      send_status(reply);
    }
  }

  bool wait_for_decisions(size_t app, size_t count, std::chrono::milliseconds timeout)
  {
    std::unique_lock<std::mutex> lock(mutex);
    return changed.wait_for(lock, timeout, [&] { return decisions.at(app).size() >= count; });
  }

  std::mutex mutex;
  std::condition_variable changed;
  std::array<std::vector<dfmessages::TriggerDecision>, 2> decisions;
  std::array<std::set<dfmessages::trigger_number_t>, 2> requests;
};

BOOST_AUTO_TEST_CASE(CompletionMonitoring)
{
  auto dfo = appfwk::make_module("DFOModule", "test");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);
  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  TestReceipts receipts;
  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback([&](const auto& decision) { receipts.decision(0, decision); });
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([&](const auto& request) { receipts.request(0, request, *this); });
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);

  dfo->execute_command("start", start_data);
  status_0.busy_threshold = 2;
  auto_respond_to_status_requests_0 = true;
  send_status(status_0);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  struct MonitoringSnapshot
  {
    dfmodules::opmon::DFOInfo dfo;
    std::map<std::string, dfmodules::opmon::TriggerInfo> by_type;
    std::vector<dfmodules::opmon::TRCompleteInfo> completions;
  };
  auto collect_monitoring = [&]() {
    opmgr.collect();
    auto entries = opmgr.get_backend_facility()->get_entries(std::regex(".*(DFOInfo|TriggerInfo|TRCompleteInfo)"));
    MonitoringSnapshot snapshot;
    size_t dfo_count = 0;
    for (const auto& entry : entries) {
      if (entry.measurement().ends_with("DFOInfo")) {
        snapshot.dfo = opmonlib::from_entry<dfmodules::opmon::DFOInfo>(entry);
        ++dfo_count;
      } else if (entry.measurement().ends_with("TriggerInfo")) {
        BOOST_REQUIRE_EQUAL(entry.custom_origin().count("type"), 1);
        snapshot.by_type.emplace(entry.custom_origin().at("type"),
                                 opmonlib::from_entry<dfmodules::opmon::TriggerInfo>(entry));
      } else {
        snapshot.completions.push_back(opmonlib::from_entry<dfmodules::opmon::TRCompleteInfo>(entry));
      }
    }
    BOOST_REQUIRE_EQUAL(dfo_count, 1);
    return snapshot;
  };
  auto check_trigger_info = [&](const MonitoringSnapshot& snapshot,
                                uint64_t received_unknown,  // NOLINT(build/unsigned)
                                uint64_t completed_unknown, // NOLINT(build/unsigned)
                                uint64_t failed_unknown,    // NOLINT(build/unsigned)
                                uint64_t received_timing,   // NOLINT(build/unsigned)
                                uint64_t completed_timing,  // NOLINT(build/unsigned)
                                uint64_t failed_timing) {   // NOLINT(build/unsigned)
    BOOST_REQUIRE_EQUAL(snapshot.by_type.size(), 2);
    const auto unknown =
      trgdataformats::trigger_candidate_type_to_string(trgdataformats::TriggerCandidateData::Type::kUnknown);
    const auto timing =
      trgdataformats::trigger_candidate_type_to_string(trgdataformats::TriggerCandidateData::Type::kTiming);
    BOOST_REQUIRE_EQUAL(snapshot.by_type.count(unknown), 1);
    BOOST_REQUIRE_EQUAL(snapshot.by_type.count(timing), 1);
    BOOST_CHECK_EQUAL(snapshot.by_type.at(unknown).received(), received_unknown);
    BOOST_CHECK_EQUAL(snapshot.by_type.at(unknown).completed(), completed_unknown);
    BOOST_CHECK_EQUAL(snapshot.by_type.at(unknown).failed(), failed_unknown);
    BOOST_CHECK_EQUAL(snapshot.by_type.at(timing).received(), received_timing);
    BOOST_CHECK_EQUAL(snapshot.by_type.at(timing).completed(), completed_timing);
    BOOST_CHECK_EQUAL(snapshot.by_type.at(timing).failed(), failed_timing);
  };
  auto check_completion =
    [&](const MonitoringSnapshot& snapshot, uint64_t number, uint64_t type, uint32_t flags) { // NOLINT(build/unsigned)
      BOOST_REQUIRE_EQUAL(snapshot.completions.size(), 1);
      const auto& info = snapshot.completions.front();
      BOOST_CHECK_EQUAL(info.tr_number(), number);
      BOOST_CHECK_EQUAL(info.run_number(), 1);
      BOOST_CHECK_EQUAL(info.trigger_type(), type);
      BOOST_CHECK_EQUAL(info.error_flags(), flags);
      BOOST_CHECK_GT(info.completion_time(), 0);
    };

  send_trigdec(70, false, 3);
  BOOST_REQUIRE(receipts.wait_for_decisions(0, 1, std::chrono::seconds(2)));
  auto snapshot = collect_monitoring();
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_received(), 1);
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_completed(), 0);
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_failed(), 0);
  BOOST_CHECK(snapshot.completions.empty());
  check_trigger_info(snapshot, 1, 0, 0, 1, 0, 0);

  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_0.recently_completed_triggers.insert({ { 1, 70 }, 0 });
    send_status(status_0);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  snapshot = collect_monitoring();
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_completed(), 1);
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_failed(), 0);
  check_trigger_info(snapshot, 0, 1, 0, 0, 1, 0);
  check_completion(snapshot, 70, 3, 0);

  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_0.recently_completed_triggers.clear();
  }
  send_trigdec(71, false, 2);
  BOOST_REQUIRE(receipts.wait_for_decisions(0, 2, std::chrono::seconds(2)));
  constexpr auto flags =
    static_cast<uint16_t>(dfmessages::TriggerRecordErrorFlags::kTRBTimeout) |             // NOLINT(build/unsigned)
    static_cast<uint16_t>(dfmessages::TriggerRecordErrorFlags::kDataWriterFailedToWrite); // NOLINT(build/unsigned)
  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_0.recently_completed_triggers.insert({ { 1, 71 }, flags });
    send_status(status_0);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  snapshot = collect_monitoring();
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_received(), 1);
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_completed(), 1);
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_failed(), 1);
  check_trigger_info(snapshot, 0, 0, 0, 1, 1, 1);
  check_completion(snapshot, 71, 2, flags);

  {
    std::lock_guard<std::mutex> lock(status_mutex);
    send_status(status_0);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  snapshot = collect_monitoring();
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_completed(), 0);
  BOOST_CHECK_EQUAL(snapshot.dfo.decisions_failed(), 0);
  check_trigger_info(snapshot, 0, 0, 0, 0, 0, 0);
  BOOST_CHECK(snapshot.completions.empty());

  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);
  dec_recv->remove_callback();
  req_recv->remove_callback();
  inh_recv->remove_callback();
}

BOOST_AUTO_TEST_CASE(Reallocate_Writing)
{
  TLOG() << "Test case Reallocate_Writing BEGIN";
  auto dfo = appfwk::make_module("DFOModule", "test_realloc");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);
  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  TestReceipts receipts;

  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback([&](const auto& decision) { receipts.decision(0, decision); });
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([&](const auto& request) { receipts.request(0, request, *this); });
  auto dec_recv_1 = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df1");
  dec_recv_1->add_callback([&](const auto& decision) { receipts.decision(1, decision); });
  auto req_recv_1 = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df1");
  req_recv_1->add_callback([&](const auto& request) { receipts.request(1, request, *this); });
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  status_0.busy_threshold = 2;
  status_1.busy_threshold = 2;
  std::atomic<bool> send_status_0 = true;
  std::atomic<bool> send_status_1 = true;
  std::jthread heartbeat_thread([&](std::stop_token stoken) {
    while (!stoken.stop_requested()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      std::lock_guard<std::mutex> lock(status_mutex);
      if (send_status_0) {
        send_status(status_0);
      }
      if (send_status_1) {
        send_status(status_1);
      }
    }
  });
  auto_respond_to_status_requests_0 = true;
  auto_respond_to_status_requests_1 = true;
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  send_trigdec(40);
  BOOST_CHECK(receipts.wait_for_decisions(0, 1, std::chrono::seconds(2)));
  {
    std::lock_guard<std::mutex> lock(receipts.mutex);
    BOOST_CHECK_EQUAL(receipts.decisions[0].size(), 1);
    if (!receipts.decisions[0].empty()) {
      BOOST_CHECK_EQUAL(receipts.decisions[0].back().trigger_number, 40);
    }
    BOOST_CHECK_EQUAL(receipts.decisions[1].size(), 0);
  }

  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_0.trigger_id.trigger_number = 0;
    status_0.triggers_writing.insert({ 1, 40 });
    send_status(status_0);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  send_status_0 = false;
  auto_respond_to_status_requests_0 = false;
  TLOG() << "Waiting for DF app with a writing trigger to become stale";
  BOOST_CHECK(receipts.wait_for_decisions(1, 1, std::chrono::seconds(7)));
  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_0.triggers_writing.clear();
    send_status(status_0);
  }
  {
    std::lock_guard<std::mutex> lock(receipts.mutex);
    BOOST_CHECK_EQUAL(receipts.decisions[1].size(), 1);
    if (!receipts.decisions[1].empty()) {
      BOOST_CHECK_EQUAL(receipts.decisions[1].back().trigger_number, 40);
    }
    BOOST_CHECK_EQUAL(receipts.requests[1].count(40), 1);
  }

  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_1.trigger_id.trigger_number = 0;
    status_1.recently_completed_triggers.insert({ { 1, 40 }, 0 });
    send_status(status_1);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(100));

  auto metric = get_dfo_info();
  BOOST_CHECK_EQUAL(metric.decisions_completed(), 1);
  BOOST_CHECK_EQUAL(metric.pending_trigger_decisions(), 0);

  heartbeat_thread.request_stop();
  heartbeat_thread.join();
  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  dec_recv->remove_callback();
  dec_recv_1->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
  req_recv_1->remove_callback();
  TLOG() << "Test case Reallocate_Writing END";
}

BOOST_AUTO_TEST_CASE(DFAppInError)
{
  TLOG() << "Test case DFAppInError BEGIN";
  auto dfo = appfwk::make_module("DFOModule", "test_realloc");
  opmgr.register_node("dfo", dfo);
  dfo->init(cfgMgr);

  appfwk::DAQModule::CommandData_t null_data;
  appfwk::DAQModule::CommandData_t start_data;
  start_data.emplace("run", 1);
  dfo->execute_command("conf", null_data);

  auto iom = iomanager::IOManager::get();
  TestReceipts receipts;

  auto dec_recv = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df0");
  dec_recv->add_callback([&](const auto& decision) { receipts.decision(0, decision); });
  auto req_recv = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df0");
  req_recv->add_callback([&](const auto& request) { receipts.request(0, request, *this); });
  auto dec_recv_1 = iom->get_receiver<dfmessages::TriggerDecision>("trigdec_df1");
  dec_recv_1->add_callback([&](const auto& decision) { receipts.decision(1, decision); });
  auto req_recv_1 = iom->get_receiver<dfmessages::DataflowStatusRequest>("df_status_request_df1");
  req_recv_1->add_callback([&](const auto& request) { receipts.request(1, request, *this); });
  auto inh_recv = iom->get_receiver<dfmessages::TriggerInhibit>("triginh");
  inh_recv->add_callback(recv_triginh);

  dfo->execute_command("start", start_data);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  status_0.in_error = true;
  status_1.in_error = false;
  status_0.busy_threshold = 2;
  status_1.busy_threshold = 2;
  send_status(status_0);
  send_status(status_1);
  auto_respond_to_status_requests_0 = true;
  auto_respond_to_status_requests_1 = true;
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  send_trigdec(41);
  BOOST_CHECK(receipts.wait_for_decisions(1, 1, std::chrono::seconds(2)));

  {
    std::lock_guard<std::mutex> lock(receipts.mutex);
    BOOST_CHECK_EQUAL(receipts.decisions[0].size(), 0);
    BOOST_CHECK_EQUAL(receipts.decisions[1].size(), 1);
    if (!receipts.decisions[1].empty()) {
      BOOST_CHECK_EQUAL(receipts.decisions[1].back().trigger_number, 41);
    }
    BOOST_CHECK_EQUAL(receipts.requests[0].count(41), 1);
    BOOST_CHECK_EQUAL(receipts.requests[1].count(41), 1);
  }

  {
    std::lock_guard<std::mutex> lock(status_mutex);
    status_1.trigger_id.trigger_number = 0;
    status_1.recently_completed_triggers.insert({ { 1, 41 }, 0 });
    send_status(status_1);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  dfo->execute_command("drain_dataflow", null_data);
  dfo->execute_command("stop", null_data);
  dfo->execute_command("scrap", null_data);

  status_0.in_error = false;

  dec_recv->remove_callback();
  dec_recv_1->remove_callback();
  inh_recv->remove_callback();
  req_recv->remove_callback();
  req_recv_1->remove_callback();
  TLOG() << "Test case DFAppInError END";
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace dunedaq
