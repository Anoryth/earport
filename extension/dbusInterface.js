/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2024 EarPort Contributors
 *
 * Shared D-Bus interface definition for io.github.anoryth.EarPort1.
 * Single source of truth used by both extension.js and prefs.js —
 * keep in sync with daemon/src/dbus_service.c.
 */

export const BUS_NAME = 'io.github.anoryth.EarPort';
export const OBJECT_PATH = '/io/github/anoryth/EarPort';

export const AirPodsInterface = `
<node>
  <interface name="io.github.anoryth.EarPort1">
    <property name="Version" type="s" access="read"/>
    <property name="Connected" type="b" access="read"/>
    <property name="DeviceName" type="s" access="read"/>
    <property name="DeviceAddress" type="s" access="read"/>
    <property name="DeviceModel" type="s" access="read"/>
    <property name="DisplayName" type="s" access="read"/>
    <property name="IsHeadphones" type="b" access="read"/>
    <property name="SupportsANC" type="b" access="read"/>
    <property name="SupportsAdaptive" type="b" access="read"/>
    <property name="BatteryLeft" type="i" access="read"/>
    <property name="BatteryRight" type="i" access="read"/>
    <property name="BatteryCase" type="i" access="read"/>
    <property name="ChargingLeft" type="b" access="read"/>
    <property name="ChargingRight" type="b" access="read"/>
    <property name="ChargingCase" type="b" access="read"/>
    <property name="ListeningTimeRemaining" type="i" access="read"/>
    <property name="NoiseControlMode" type="s" access="read"/>
    <property name="ConversationalAwareness" type="b" access="read"/>
    <property name="LeftInEar" type="b" access="read"/>
    <property name="RightInEar" type="b" access="read"/>
    <property name="InCase" type="b" access="read"/>
    <property name="AdaptiveNoiseLevel" type="i" access="read"/>
    <property name="EarPauseMode" type="i" access="read"/>
    <property name="ListeningModeOff" type="b" access="read"/>
    <property name="ListeningModeTransparency" type="b" access="read"/>
    <property name="ListeningModeANC" type="b" access="read"/>
    <property name="ListeningModeAdaptive" type="b" access="read"/>
    <property name="Settings" type="a{sv}" access="read"/>
    <property name="NearbyBattery" type="a{sv}" access="read"/>
    <property name="AutoConnect" type="b" access="read"/>
    <property name="StemTrackControls" type="b" access="read"/>
    <property name="AppleHandoff" type="b" access="read"/>
    <property name="HdMic" type="b" access="read"/>
    <property name="HdMicAvailable" type="b" access="read"/>
    <property name="AudioSource" type="s" access="read"/>
    <property name="Reconnecting" type="b" access="read"/>
    <method name="SetNoiseControlMode">
      <arg type="s" name="mode" direction="in"/>
    </method>
    <method name="SetConversationalAwareness">
      <arg type="b" name="enabled" direction="in"/>
    </method>
    <method name="SetAdaptiveNoiseLevel">
      <arg type="i" name="level" direction="in"/>
    </method>
    <method name="SetEarPauseMode">
      <arg type="i" name="mode" direction="in"/>
    </method>
    <method name="SetListeningModes">
      <arg type="b" name="off" direction="in"/>
      <arg type="b" name="transparency" direction="in"/>
      <arg type="b" name="anc" direction="in"/>
      <arg type="b" name="adaptive" direction="in"/>
    </method>
    <method name="SetSetting">
      <arg type="s" name="key" direction="in"/>
      <arg type="v" name="value" direction="in"/>
    </method>
    <method name="SetStemTrackControls">
      <arg type="b" name="enabled" direction="in"/>
    </method>
    <method name="SetAutoConnect">
      <arg type="b" name="enabled" direction="in"/>
    </method>
    <method name="ClaimAudio"/>
    <method name="Connect"/>
    <method name="ResearchSend">
      <arg type="ay" name="packet" direction="in"/>
    </method>
    <method name="SetAppleHandoff">
      <arg type="b" name="enabled" direction="in"/>
    </method>
    <method name="SetHdMic">
      <arg type="b" name="enabled" direction="in"/>
    </method>
    <method name="SetRecording">
      <arg type="b" name="recording" direction="in"/>
    </method>
    <method name="SetDisplayName">
      <arg type="s" name="name" direction="in"/>
    </method>
    <signal name="DeviceConnected">
      <arg type="s" name="address"/>
      <arg type="s" name="name"/>
    </signal>
    <signal name="DeviceDisconnected">
      <arg type="s" name="address"/>
      <arg type="s" name="name"/>
    </signal>
    <signal name="BatteryChanged">
      <arg type="i" name="left"/>
      <arg type="i" name="right"/>
      <arg type="i" name="case_battery"/>
    </signal>
    <signal name="NoiseControlModeChanged">
      <arg type="s" name="mode"/>
    </signal>
    <signal name="EarDetectionChanged">
      <arg type="b" name="leftInEar"/>
      <arg type="b" name="rightInEar"/>
    </signal>
    <signal name="SpeakingChanged">
      <arg type="b" name="speaking"/>
    </signal>
    <signal name="PausedForSleep"/>
    <signal name="MicrophoneMuted">
      <arg type="b" name="muted"/>
    </signal>
    <signal name="MuteMicrophone"/>
  </interface>
</node>
`;
