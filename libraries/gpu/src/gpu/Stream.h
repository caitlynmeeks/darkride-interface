//
//  Stream.h
//  interface/src/gpu
//
//  Created by Sam Gateau on 10/29/2014.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//
#ifndef hifi_gpu_Stream_h
#define hifi_gpu_Stream_h

#include <vector>
#include <map>
#include <array>
#include <string>
#include <atomic>

#include <assert.h>

#include "Resource.h"
#include "Format.h"

namespace gpu {

class Element;

// Stream namespace class
class Stream {
public:

    // Possible input slots identifiers
    enum InputSlot {
        POSITION = 0,
        NORMAL = 1,
        COLOR = 2,
        TEXCOORD0 = 3,
        TEXCOORD = TEXCOORD0,
        TANGENT = 4,
        SKIN_CLUSTER_INDEX = 5,
        SKIN_CLUSTER_WEIGHT = 6,
        TEXCOORD1 = 7,
        TEXCOORD2 = 8,
        TEXCOORD3 = 9,
        TEXCOORD4 = 10,

        NUM_INPUT_SLOTS,

        DRAW_CALL_INFO = 15, // Reserve last input slot for draw call infos
    };

    typedef uint8 Slot;

    static const std::array<Element, InputSlot::NUM_INPUT_SLOTS>& getDefaultElements();

    // Frequency describer
    enum Frequency {
        PER_VERTEX = 0,
        PER_INSTANCE = 1,
    };

    // The attribute description
    // Every thing that is needed to detail a stream attribute and how to interpret it
    class Attribute {
    public:
        Attribute() {}

        Attribute(Slot slot, Slot channel, Element element, Offset offset = 0, Frequency frequency = PER_VERTEX) :
            _slot(slot),
            _channel(channel),
            _element(element),
            _offset(offset),
            _frequency(frequency)
        {}

        Slot _slot{ POSITION }; // Logical slot assigned to the attribute
        Slot _channel{ POSITION }; // index of the channel where to get the data from
        Element _element{ Element::VEC3F_XYZ };
        Offset _offset{ 0 };
        uint32 _frequency{ PER_VERTEX };

        // Size of the 
        uint32 getSize() const { return _element.getSize(); }

        // Generate a string key describing the attribute uniquely
        std::string getKey() const;
    };

    // Stream Format is describing how to feed a list of attributes from a bunch of stream buffer channels
    class Format {
    public:
        typedef std::map< Slot, Attribute > AttributeMap;

        class ChannelInfo {
        public:
            std::vector< Slot > _slots;
            std::vector< Offset > _offsets;
            Offset _stride;
            uint32 _netSize;

            ChannelInfo() : _stride(0), _netSize(0) {}
        };
        typedef std::map< Slot, ChannelInfo > ChannelMap;

        // WHERE THE FORMAT COMES FROM, for the Vulkan backend's table of format contents (gpu-vk VKPipeline.h,
        // FormatContentTable): written in the engine's code or by the model loader (Origin::Code, the default), or
        // built at run time from a mesh's own attribute list (Origin::MeshAttributes: graphics::Mesh::evalVertexFormat
        // is its one maker, and every script that makes or changes a mesh reaches it). Fixed when the format is made.
        // It is NOT part of the content: two formats with one layout share one number, whichever origin they have.
        // IT IS NOT A MEMBER OF ITS OWN: it is the top bit of the generation word below (clear = Code, as every
        // format's word began before there was an origin), set by this constructor and by nothing else, and kept by
        // the one place that changes the word (evaluateCache). So the class has the size and the default
        // constructor it had: code that makes a Format without an origin compiles to what it was (a file of the
        // frozen lists does, HmdDisplayPlugin.cpp).
        enum class Origin : uint8_t { Code, MeshAttributes };
        Format() = default;
        explicit Format(Origin origin)
            : _contentGeneration(origin == Origin::MeshAttributes ? (ORIGIN_BIT | 1u) : 1u) {}
        Origin origin() const {
            const uint32_t word = _contentGeneration.load(std::memory_order_acquire);
            return (word & ORIGIN_BIT) ? Origin::MeshAttributes : Origin::Code;
        }

        size_t getNumAttributes() const { return _attributes.size(); }
        const AttributeMap& getAttributes() const { return _attributes; }

        size_t getNumChannels() const { return _channels.size(); }
        const ChannelMap& getChannels() const { return _channels; }
        Offset getChannelStride(Slot channel) const { return _channels.at(channel)._stride; }

        size_t getElementTotalSize() const { return _elementTotalSize; }

        bool setAttribute(Slot slot, Slot channel, Element element, Offset offset = 0, Frequency frequency = PER_VERTEX);
        bool setAttribute(Slot slot, Frequency frequency = PER_VERTEX);
        bool setAttribute(Slot slot, Slot channel, Frequency frequency = PER_VERTEX);

        bool hasAttribute(Slot slot) const { return (_attributes.find(slot) != _attributes.end()); }
        Attribute getAttribute(Slot slot) const;

        const std::string& getKey() const { return _key; }

        const GPUObjectPointer gpuObject{};

        // The format's CONTENT as a number, kept by the format, so a backend that draws with it never walks the
        // attribute map at a draw (the Vulkan backend's pipeline key). THE RULE: a setter pays one increment and
        // nothing is read or written here at a draw by OpenGL. Two words:
        //   the generation: every change of the content bumps it (evaluateCache, which every setter and the frame
        //   reader end in);
        //   the numbered word: the generation the content was numbered at (high 32 bits) and the number (low 32, 0 =
        //   never numbered). A backend asks by reading both: equal generations = the number is the content's; else it
        //   reads the generation, walks the attributes, gets the number from the process's table and writes the word
        //   with the generation it read BEFORE the walk (a setter that ran meanwhile makes the next ask walk again).
        // The format gives no number itself and asks no table.
        // The two atomics take away the format's implicit copy and move: a Format is held by pointer everywhere
        // (FormatPointer). Do not add a copy constructor to get one back: a copy would carry a number that is not
        // the copy's own.
        uint32_t contentGeneration() const { return _contentGeneration.load(std::memory_order_acquire); }
        uint64_t contentNumbered() const { return _contentNumbered.load(std::memory_order_acquire); }
        void setContentNumbered(uint32_t generation, uint32_t number) const {
            _contentNumbered.store(((uint64_t)generation << 32) | number, std::memory_order_release);
        }

    protected:
        AttributeMap _attributes;
        ChannelMap _channels;
        uint32 _elementTotalSize { 0 };
        std::string _key;
        // bit 31: the origin (see Origin above), never changed after the constructor; bits 0-30: the generation
        static constexpr uint32_t ORIGIN_BIT = 0x80000000u;
        std::atomic<uint32_t> _contentGeneration { 1 };
        mutable std::atomic<uint64_t> _contentNumbered { 0 };

        friend class Serializer;
        friend class Deserializer;
        void evaluateCache();
    };

    typedef std::shared_ptr<Format> FormatPointer;
};

typedef std::vector< Offset > Offsets;

// Buffer Stream is a container of N Buffers and their respective Offsets and Srides representing N consecutive channels.
// A Buffer Stream can be assigned to the Batch to set several stream channels in one call
class BufferStream {
public:
    using Strides = Offsets;

    void clear() { _buffers.clear(); _offsets.clear(); _strides.clear(); }
    void addBuffer(const BufferPointer& buffer, Offset offset, Offset stride);

    const Buffers& getBuffers() const { return _buffers; }
    const Offsets& getOffsets() const { return _offsets; }
    const Strides& getStrides() const { return _strides; }
    size_t getNumBuffers() const { return _buffers.size(); }

    BufferStream makeRangedStream(uint32 offset, uint32 count = -1) const;

    BufferStream& operator = (const BufferStream& src) = default;

protected:
    Buffers _buffers;
    Offsets _offsets;
    Strides _strides;
};
typedef std::shared_ptr<BufferStream> BufferStreamPointer;

};


#endif
