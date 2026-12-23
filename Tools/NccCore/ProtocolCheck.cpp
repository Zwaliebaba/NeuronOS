// Tools/NccCore/ProtocolCheck.cpp
#include "pch.h"

#include "Tools/NccCore/ProtocolCheck.h"

#include <bitset>
#include <cstdint>
#include <map>
#include <vector>

namespace Neuron::NccCore
{
namespace
{

/// A set of the states a handle may be in: the state numbers 0 to 254, and 255 for closed.
constexpr std::size_t STATE_NUMBER_COUNT = 256;

using StateSet = std::bitset<STATE_NUMBER_COUNT>;

/// How deeply the walk of the tree calls itself: as far as the generator goes, which is the parser's ceiling with room
/// for the nodes it adds.
constexpr std::uint32_t WALK_DEPTH_MAX = 8 * NESTING_DEPTH_MAX;

/// What a call does to the sets of states, as the data flow reads it.
enum class ActionKind : std::uint8_t
{
  Followed,     // an operation on the import's own handle: checked, and moves the handle's state
  Retried,      // the same under NC_RETRY or NC_LOOK_UP: it is about a write made in a state the handle had earlier
  Havoc,        // leaves one interface's handle in any state its protocol can reach
  HavocAll,     // the same for every import
  CallFunction, // the same for each interface the function may call
};

struct Action
{
  ActionKind kind = ActionKind::HavocAll;
  std::uint32_t interfaceIndex = 0; // Followed, Retried, Havoc: in the layout's list
  std::uint32_t operationIndex = 0; // Followed, Retried
  std::uint32_t function = 0;       // CallFunction: its place in the layout's functions
  std::uint32_t order = 0;          // the place in the order ncc evaluates the function
  ExprId call = NO_NODE;
};

struct Block
{
  std::vector<Action> actions;
  std::vector<std::uint32_t> successors;
};

/// One function as a graph of blocks: each holds the calls it makes in the order ncc makes them, and where it can go on.
/// Block 0 is the entry. There are at most a few blocks for each statement and each `&&`, `||` or `?:`, so the graph is
/// no larger than the tree it was made from.
struct Graph
{
  std::vector<Block> blocks;
};

class GraphBuilder
{
public:
  GraphBuilder(const Program& _program, const ProgramLayout& _layout) noexcept
    : m_program(_program),
      m_layout(_layout)
  {
  }

  [[nodiscard]] std::expected<Graph, CompileError> Build(const Decl& _function) noexcept
  {
    m_graph = Graph{};
    m_current = NewBlock();
    m_order = 0;
    m_labels.assign(_function.labelCount, NO_NODE);
    m_targets.clear();
    m_caseBlocks.clear();
    m_error = CompileError{};
    Statement(_function.body, 0);
    if (m_error.fault != CompileFault::None)
    {
      return std::unexpected(m_error);
    }
    return std::move(m_graph);
  }

private:
  struct Targets
  {
    std::uint32_t breakBlock = 0;
    std::uint32_t continueBlock = 0;
  };

  std::uint32_t NewBlock() noexcept
  {
    m_graph.blocks.emplace_back();
    return static_cast<std::uint32_t>(m_graph.blocks.size() - 1);
  }

  void Edge(std::uint32_t _from, std::uint32_t _to) noexcept
  {
    m_graph.blocks[_from].successors.push_back(_to);
  }

  /// Goes on in a block no path leads to, after a jump: nothing in it is reached, unless a label leads back in.
  void Dead() noexcept
  {
    m_current = NewBlock();
  }

  std::uint32_t LabelBlock(std::uint32_t _label) noexcept
  {
    if (_label >= m_labels.size())
    {
      m_labels.resize(static_cast<std::size_t>(_label) + 1, NO_NODE);
    }
    if (m_labels[_label] == NO_NODE)
    {
      m_labels[_label] = NewBlock();
    }
    return m_labels[_label];
  }

  bool TooDeep(std::uint32_t _depth, Place _place) noexcept
  {
    if (_depth > WALK_DEPTH_MAX)
    {
      if (m_error.fault == CompileFault::None)
      {
        m_error = CompileError{CompileFault::NestedTooDeeply, _place};
      }
      return true;
    }
    return m_error.fault != CompileFault::None;
  }

  /// The expression under any conversions, which the generator does not look through and the check does.
  ExprId Stripped(ExprId _expr) const noexcept
  {
    while (_expr != NO_NODE && m_program.expressions[_expr].kind == ExprKind::Convert && m_program.expressions[_expr].first != NO_NODE)
    {
      _expr = m_program.expressions[_expr].first;
    }
    return _expr;
  }

  /// The imported interface that `_expr` is the handle of, through conversions only; else NO_NODE.
  std::uint32_t ImportOf(ExprId _expr) const noexcept
  {
    const ExprId stripped = Stripped(_expr);
    if (stripped == NO_NODE || m_program.expressions[stripped].kind != ExprKind::ImportHandle)
    {
      return NO_NODE;
    }
    const Expr& handle = m_program.expressions[stripped];
    const std::string_view name = m_program.types.RecordOf(m_program.types.Unqualified(handle.operationType)).tag;
    for (std::uint32_t index = 0; index < m_layout.interfaces.size(); ++index)
    {
      const ListedInterface& listed = m_layout.interfaces[index];
      if (listed.role == PCode::InterfaceRole::Imported && listed.shape.name == name)
      {
        return index;
      }
    }
    return NO_NODE;
  }

  void Add(ActionKind _kind, std::uint32_t _interface, std::uint32_t _operation, std::uint32_t _function, ExprId _call) noexcept
  {
    Action action;
    action.kind = _kind;
    action.interfaceIndex = _interface;
    action.operationIndex = _operation;
    action.function = _function;
    action.order = m_order++;
    action.call = _call;
    m_graph.blocks[m_current].actions.push_back(action);
  }

  /// A call, after its callee and arguments: what it does to the sets.
  void CallAction(ExprId _id, const Expr& _call) noexcept
  {
    const Expr& callee = m_program.expressions[Stripped(_call.first)];
    if (callee.kind != ExprKind::FunctionAddress)
    {
      Add(ActionKind::HavocAll, 0, 0, 0, _id);
      return;
    }
    const DeclId definition = m_layout.definitions[callee.decl];
    if (m_program.declarations[definition].isBuiltIn)
    {
      return;
    }
    const OperationPlace place = m_layout.operationPlaces[callee.decl];
    if (place.interfaceIndex == NO_NODE)
    {
      const std::uint32_t number = m_layout.functionNumbers[definition];
      if (number == 0)
      {
        Add(ActionKind::HavocAll, 0, 0, 0, _id);
      }
      else
      {
        Add(ActionKind::CallFunction, 0, 0, number - 1, _id);
      }
      return;
    }
    // An operation of an import. Its handle is parameter 0; the handle of another import, anywhere among the arguments,
    // may be changed by it as well.
    const bool isFollowed = _call.argumentCount > 0 && ImportOf(m_program.arguments[_call.argumentFirst]) == place.interfaceIndex;
    if (isFollowed)
    {
      Add(_call.attempt != PCode::CallAttempt::First ? ActionKind::Retried : ActionKind::Followed, place.interfaceIndex,
          place.operationIndex, 0, _id);
    }
    else
    {
      Add(ActionKind::Havoc, place.interfaceIndex, 0, 0, _id);
    }
    for (std::uint32_t index = isFollowed ? 1 : 0; index < _call.argumentCount; ++index)
    {
      const std::uint32_t other = ImportOf(m_program.arguments[_call.argumentFirst + index]);
      if (other != NO_NODE)
      {
        Add(ActionKind::Havoc, other, 0, 0, _id);
      }
    }
  }

  /// The expression's calls in the order the generator evaluates them: a node's operands from first to third, a call's
  /// callee when it is not a function's name and then its arguments, and then the call itself (FunctionGenerator's
  /// `Value`, `Plain`, `Assign`, `CompoundAssign`, `Call` and `InterfaceCall`). `&&`, `||` and `?:` branch as `Logical`
  /// and `Conditional` do.
  void Expression(ExprId _id, std::uint32_t _depth) noexcept
  {
    if (_id == NO_NODE)
    {
      return;
    }
    const Expr& expr = m_program.expressions[_id];
    if (TooDeep(_depth, expr.place))
    {
      return;
    }
    switch (expr.kind)
    {
    case ExprKind::LogicalAnd:
    case ExprKind::LogicalOr:
    {
      Expression(expr.first, _depth + 1);
      const std::uint32_t decider = m_current;
      const std::uint32_t second = NewBlock();
      const std::uint32_t done = NewBlock();
      Edge(decider, second);
      Edge(decider, done);
      m_current = second;
      Expression(expr.second, _depth + 1);
      Edge(m_current, done);
      m_current = done;
      return;
    }
    case ExprKind::Conditional:
    {
      Expression(expr.first, _depth + 1);
      const std::uint32_t decider = m_current;
      const std::uint32_t second = NewBlock();
      const std::uint32_t third = NewBlock();
      const std::uint32_t done = NewBlock();
      Edge(decider, second);
      Edge(decider, third);
      m_current = second;
      Expression(expr.second, _depth + 1);
      Edge(m_current, done);
      m_current = third;
      Expression(expr.third, _depth + 1);
      Edge(m_current, done);
      m_current = done;
      return;
    }
    case ExprKind::Call:
    {
      if (m_program.expressions[Stripped(expr.first)].kind != ExprKind::FunctionAddress)
      {
        Expression(expr.first, _depth + 1);
      }
      for (std::uint32_t index = 0; index < expr.argumentCount; ++index)
      {
        Expression(m_program.arguments[expr.argumentFirst + index], _depth + 1);
      }
      CallAction(_id, expr);
      return;
    }
    case ExprKind::CompoundLiteral:
      InitialValue(expr.decl, _depth + 1);
      return;
    default:
      Expression(expr.first, _depth + 1);
      Expression(expr.second, _depth + 1);
      Expression(expr.third, _depth + 1);
      return;
    }
  }

  /// A local's first value: the pieces, in order (FunctionGenerator's `Declaration`).
  void InitialValue(DeclId _decl, std::uint32_t _depth) noexcept
  {
    const Decl& decl = m_program.declarations[_decl];
    if (decl.initializer == NO_NODE)
    {
      return;
    }
    const Initializer& initializer = m_program.initializers[decl.initializer];
    for (std::uint32_t index = 0; index < initializer.pieceCount; ++index)
    {
      const InitPiece& piece = m_program.pieces[initializer.pieceFirst + index];
      if (piece.kind == PieceKind::Value)
      {
        Expression(piece.value, _depth);
      }
    }
  }

  void Statement(StmtId _id, std::uint32_t _depth) noexcept
  {
    if (_id == NO_NODE)
    {
      return;
    }
    const Stmt& stmt = m_program.statements[_id];
    if (TooDeep(_depth, stmt.place))
    {
      return;
    }
    switch (stmt.kind)
    {
    case StmtKind::Null:
      return;
    case StmtKind::Expression:
      Expression(stmt.expr, _depth + 1);
      return;
    case StmtKind::Compound:
      for (std::uint32_t index = 0; index < stmt.childCount; ++index)
      {
        Statement(m_program.children[stmt.childFirst + index], _depth + 1);
      }
      return;
    case StmtKind::If:
    {
      Expression(stmt.expr, _depth + 1);
      const std::uint32_t decider = m_current;
      const std::uint32_t body = NewBlock();
      const std::uint32_t done = NewBlock();
      Edge(decider, body);
      m_current = body;
      Statement(stmt.body, _depth + 1);
      Edge(m_current, done);
      if (stmt.otherwise == NO_NODE)
      {
        Edge(decider, done);
      }
      else
      {
        const std::uint32_t otherwise = NewBlock();
        Edge(decider, otherwise);
        m_current = otherwise;
        Statement(stmt.otherwise, _depth + 1);
        Edge(m_current, done);
      }
      m_current = done;
      return;
    }
    case StmtKind::While:
    {
      const std::uint32_t head = NewBlock();
      const std::uint32_t body = NewBlock();
      const std::uint32_t done = NewBlock();
      Edge(m_current, head);
      m_current = head;
      m_targets[_id] = Targets{done, head};
      Expression(stmt.expr, _depth + 1);
      Edge(m_current, body);
      Edge(m_current, done);
      m_current = body;
      Statement(stmt.body, _depth + 1);
      Edge(m_current, head);
      m_current = done;
      return;
    }
    case StmtKind::DoWhile:
    {
      const std::uint32_t top = NewBlock();
      const std::uint32_t next = NewBlock();
      const std::uint32_t done = NewBlock();
      Edge(m_current, top);
      m_current = top;
      m_targets[_id] = Targets{done, next};
      Statement(stmt.body, _depth + 1);
      Edge(m_current, next);
      m_current = next;
      Expression(stmt.expr, _depth + 1);
      Edge(m_current, top);
      Edge(m_current, done);
      m_current = done;
      return;
    }
    case StmtKind::For:
    {
      Statement(stmt.init, _depth + 1);
      const std::uint32_t head = NewBlock();
      const std::uint32_t body = NewBlock();
      const std::uint32_t next = NewBlock();
      const std::uint32_t done = NewBlock();
      Edge(m_current, head);
      m_current = head;
      m_targets[_id] = Targets{done, next};
      if (stmt.expr != NO_NODE)
      {
        Expression(stmt.expr, _depth + 1);
        Edge(m_current, done);
      }
      Edge(m_current, body);
      m_current = body;
      Statement(stmt.body, _depth + 1);
      Edge(m_current, next);
      m_current = next;
      Expression(stmt.step, _depth + 1);
      Edge(m_current, head);
      m_current = done;
      return;
    }
    case StmtKind::Switch:
    {
      Expression(stmt.expr, _depth + 1);
      const std::uint32_t decider = m_current;
      const std::uint32_t done = NewBlock();
      m_targets[_id] = Targets{done, 0};
      bool hasDefault = false;
      for (std::uint32_t index = 0; index < stmt.childCount; ++index)
      {
        const StmtId child = m_program.children[stmt.childFirst + index];
        const std::uint32_t block = NewBlock();
        m_caseBlocks[child] = block;
        Edge(decider, block);
        hasDefault = hasDefault || m_program.statements[child].kind == StmtKind::Default;
      }
      if (!hasDefault)
      {
        Edge(decider, done);
      }
      Dead();
      Statement(stmt.body, _depth + 1);
      Edge(m_current, done);
      m_current = done;
      return;
    }
    case StmtKind::Case:
    case StmtKind::Default:
    {
      const auto found = m_caseBlocks.find(_id);
      if (found != m_caseBlocks.end())
      {
        Edge(m_current, found->second);
        m_current = found->second;
      }
      Statement(stmt.body, _depth + 1);
      return;
    }
    case StmtKind::Break:
      Edge(m_current, m_targets[stmt.target].breakBlock);
      Dead();
      return;
    case StmtKind::Continue:
      Edge(m_current, m_targets[stmt.target].continueBlock);
      Dead();
      return;
    case StmtKind::Return:
      Expression(stmt.expr, _depth + 1);
      Dead();
      return;
    case StmtKind::Goto:
      Edge(m_current, LabelBlock(stmt.label));
      Dead();
      return;
    case StmtKind::Label:
    {
      const std::uint32_t block = LabelBlock(stmt.label);
      Edge(m_current, block);
      m_current = block;
      Statement(stmt.body, _depth + 1);
      return;
    }
    case StmtKind::Declaration:
      InitialValue(stmt.decl, _depth + 1);
      return;
    }
  }

  const Program& m_program;
  const ProgramLayout& m_layout;
  Graph m_graph;
  std::uint32_t m_current = 0;
  std::uint32_t m_order = 0;
  std::vector<std::uint32_t> m_labels;
  std::map<StmtId, Targets> m_targets;
  std::map<StmtId, std::uint32_t> m_caseBlocks;
  CompileError m_error;
};

/// The sets of states of every import, one for each interface of the layout's list (the others stay empty).
using Sets = std::vector<StateSet>;

class Check
{
public:
  Check(const Program& _program, const ProgramLayout& _layout) noexcept
    : m_program(_program),
      m_layout(_layout)
  {
  }

  [[nodiscard]] std::expected<void, CompileError> Run() noexcept
  {
    const std::size_t interfaceCount = m_layout.interfaces.size();
    m_reachable.assign(interfaceCount, StateSet{});
    bool hasImport = false;
    for (std::size_t index = 0; index < interfaceCount; ++index)
    {
      if (m_layout.interfaces[index].role == PCode::InterfaceRole::Imported)
      {
        hasImport = true;
        m_reachable[index] = Reachable(m_layout.interfaces[index].shape);
      }
    }
    if (!hasImport)
    {
      return {};
    }

    std::vector<Graph> graphs;
    graphs.reserve(m_layout.functions.size());
    GraphBuilder builder(m_program, m_layout);
    for (const DeclId function : m_layout.functions)
    {
      std::expected<Graph, CompileError> graph = builder.Build(m_program.declarations[function]);
      if (!graph)
      {
        return std::unexpected(graph.error());
      }
      graphs.push_back(std::move(*graph));
    }
    Summarize(graphs);
    for (const Graph& graph : graphs)
    {
      std::expected<void, CompileError> checked = CheckFunction(graph);
      if (!checked)
      {
        return checked;
      }
    }
    return {};
  }

private:
  /// The states a handle can be in: every state an operation can lead to from the first, by either effect.
  static StateSet Reachable(const InterfaceShape& _shape) noexcept
  {
    StateSet reached;
    reached.set(0);
    bool grew = true;
    while (grew)
    {
      grew = false;
      for (std::size_t state = 0; state < STATE_NUMBER_COUNT; ++state)
      {
        if (!reached.test(state))
        {
          continue;
        }
        for (const OperationShape& operation : _shape.operations)
        {
          if (state >= operation.parts.protocol.size() || !operation.parts.protocol[state].isAllowed)
          {
            continue;
          }
          for (const std::uint8_t next : {operation.parts.protocol[state].stateWhenDone, operation.parts.protocol[state].stateWhenNone})
          {
            if (!reached.test(next))
            {
              reached.set(next);
              grew = true;
            }
          }
        }
      }
    }
    return reached;
  }

  bool IsImport(std::size_t _interface) const noexcept
  {
    return m_layout.interfaces[_interface].role == PCode::InterfaceRole::Imported;
  }

  /// For each function, the imports it may call, itself or through the functions it calls: a call through a pointer, or
  /// of what is not defined, may call every one. Recursion is allowed, so the sets grow until they stop.
  void Summarize(const std::vector<Graph>& _graphs) noexcept
  {
    const std::size_t interfaceCount = m_layout.interfaces.size();
    m_summaries.assign(_graphs.size(), std::vector<bool>(interfaceCount, false));
    std::vector<std::vector<std::uint32_t>> callees(_graphs.size());
    for (std::size_t function = 0; function < _graphs.size(); ++function)
    {
      for (const Block& block : _graphs[function].blocks)
      {
        for (const Action& action : block.actions)
        {
          switch (action.kind)
          {
          case ActionKind::Followed:
          case ActionKind::Retried:
          case ActionKind::Havoc:
            m_summaries[function][action.interfaceIndex] = true;
            break;
          case ActionKind::HavocAll:
            for (std::size_t index = 0; index < interfaceCount; ++index)
            {
              m_summaries[function][index] = IsImport(index);
            }
            break;
          case ActionKind::CallFunction:
            callees[function].push_back(action.function);
            break;
          }
        }
      }
    }
    bool grew = true;
    while (grew)
    {
      grew = false;
      for (std::size_t function = 0; function < _graphs.size(); ++function)
      {
        for (const std::uint32_t callee : callees[function])
        {
          for (std::size_t index = 0; index < interfaceCount; ++index)
          {
            if (m_summaries[callee][index] && !m_summaries[function][index])
            {
              m_summaries[function][index] = true;
              grew = true;
            }
          }
        }
      }
    }
  }

  /// What one action does to the sets. Returns false for a followed call that no state of its handle allows, which leaves
  /// the sets as they were.
  bool Apply(const Action& _action, Sets& _sets) const noexcept
  {
    switch (_action.kind)
    {
    case ActionKind::Followed:
    {
      const std::vector<ComponentWriter::ProtocolStepParts>& protocol =
        m_layout.interfaces[_action.interfaceIndex].shape.operations[_action.operationIndex].parts.protocol;
      StateSet& before = _sets[_action.interfaceIndex];
      StateSet after;
      bool isAllowed = false;
      for (std::size_t state = 0; state < STATE_NUMBER_COUNT; ++state)
      {
        if (!before.test(state))
        {
          continue;
        }
        if (state < protocol.size() && protocol[state].isAllowed)
        {
          isAllowed = true;
          after.set(protocol[state].stateWhenDone);
          after.set(protocol[state].stateWhenNone);
        }
        else
        {
          after.set(state);
        }
      }
      if (!isAllowed)
      {
        return false;
      }
      before = after;
      return true;
    }
    case ActionKind::Retried:
    {
      // The write it repeats was made in some state the protocol can reach, which may be none of those in the set: a call
      // made since, and refused because the write was not resolved, moved the set and not the handle. So the write may
      // resolve to where it leads from any of them. If there is nothing to retry, or it stays unresolved, nothing moves.
      const std::vector<ComponentWriter::ProtocolStepParts>& protocol =
        m_layout.interfaces[_action.interfaceIndex].shape.operations[_action.operationIndex].parts.protocol;
      const StateSet& reachable = m_reachable[_action.interfaceIndex];
      bool isAllowed = false;
      for (std::size_t state = 0; state < protocol.size(); ++state)
      {
        if (reachable.test(state) && protocol[state].isAllowed)
        {
          isAllowed = true;
          _sets[_action.interfaceIndex].set(protocol[state].stateWhenDone);
          _sets[_action.interfaceIndex].set(protocol[state].stateWhenNone);
        }
      }
      return isAllowed;
    }
    case ActionKind::Havoc:
      _sets[_action.interfaceIndex] = m_reachable[_action.interfaceIndex];
      return true;
    case ActionKind::HavocAll:
      for (std::size_t index = 0; index < _sets.size(); ++index)
      {
        if (IsImport(index))
        {
          _sets[index] = m_reachable[index];
        }
      }
      return true;
    case ActionKind::CallFunction:
      for (std::size_t index = 0; index < _sets.size(); ++index)
      {
        if (m_summaries[_action.function][index])
        {
          _sets[index] = m_reachable[index];
        }
      }
      return true;
    }
    return true;
  }

  /// Data flow over one function, then the first call in evaluation order that no state allows.
  std::expected<void, CompileError> CheckFunction(const Graph& _graph) const noexcept
  {
    const std::size_t blockCount = _graph.blocks.size();
    std::vector<Sets> in(blockCount);
    std::vector<bool> isReached(blockCount, false);
    std::vector<bool> isQueued(blockCount, false);
    std::vector<std::uint32_t> work;
    in[0] = m_reachable;
    isReached[0] = true;
    isQueued[0] = true;
    work.push_back(0);
    while (!work.empty())
    {
      const std::uint32_t block = work.back();
      work.pop_back();
      isQueued[block] = false;
      Sets out = in[block];
      for (const Action& action : _graph.blocks[block].actions)
      {
        (void)Apply(action, out);
      }
      for (const std::uint32_t next : _graph.blocks[block].successors)
      {
        bool changed = false;
        if (!isReached[next])
        {
          isReached[next] = true;
          in[next].assign(out.size(), StateSet{});
          changed = true;
        }
        for (std::size_t index = 0; index < out.size(); ++index)
        {
          const StateSet joined = in[next][index] | out[index];
          if (joined != in[next][index])
          {
            in[next][index] = joined;
            changed = true;
          }
        }
        if (changed && !isQueued[next])
        {
          isQueued[next] = true;
          work.push_back(next);
        }
      }
    }

    const Action* first = nullptr;
    for (std::size_t block = 0; block < blockCount; ++block)
    {
      if (!isReached[block])
      {
        continue;
      }
      Sets sets = in[block];
      for (const Action& action : _graph.blocks[block].actions)
      {
        if (!Apply(action, sets) && (first == nullptr || action.order < first->order))
        {
          first = &action;
        }
      }
    }
    if (first != nullptr)
    {
      return std::unexpected(CompileError{CompileFault::CallOutOfOrder, m_program.expressions[first->call].place});
    }
    return {};
  }

  const Program& m_program;
  const ProgramLayout& m_layout;
  Sets m_reachable;
  std::vector<std::vector<bool>> m_summaries;
};

} // namespace

std::expected<void, CompileError> CheckProtocols(const Program& _program, const ProgramLayout& _layout) noexcept
{
  return Check(_program, _layout).Run();
}

} // namespace Neuron::NccCore
